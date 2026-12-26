//! Incremental decoding within one TIFF strip or tile.
#ifndef DACOEXEC_DETAIL_TIFF_PAYLOAD_HPP
#define DACOEXEC_DETAIL_TIFF_PAYLOAD_HPP
#include <dacoexec/detail/lzw/input_dictionary.hpp>
#include <dacoexec/detail/tiff/transform.hpp>
#include <dacoexec/zlib_decoder.hpp>

namespace dacoexec::detail::tiff {
using outcome = codec::step_result;

constexpr auto more() noexcept -> outcome { return outcome::success(step_status::yielded); }

struct payload
{
  storage output_;
  std::size_t written_{};
  std::size_t stride_{};
  std::size_t run_{};
  bool repeat_{};
  lzw::input_dictionary dictionary_;
  unsigned bits_{};
  unsigned held_{};
  unsigned width_{};
  dacoexec::zlib::decoder inflater_;

  auto start(storage block, std::size_t stride) noexcept -> status
  {
    output_ = block;
    written_ = run_ = held_ = bits_ = width_ = 0;
    stride_ = stride;
    return inflater_.reset({ .max_output_bytes_ = block.size() });
  }

  [[nodiscard]] auto end() const noexcept -> outcome
  {
    if (written_ != output_.size()) { return outcome::fail({ errc::invalid_payload, field::plain_size }); }
    return outcome::success(step_status::done);
  }

  auto packbits(codec::step_io &pages) noexcept -> outcome
  {
    if (pages.input_.empty()) {
      if (!pages.state_.final_ || run_ != 0) { return pages.missing(errc::truncated_input, field::packet); }
      return end();
    }
    auto const byte = pages.input_.front();
    std::size_t used = 1;
    if (run_ == 0) {
      auto const control = std::to_integer<unsigned>(byte);
      if (control != pack_limit) {
        repeat_ = control > pack_limit;
        run_ = repeat_ ? (2 * pack_limit) + 1 - control : control + 1;
        // Each PackBits row is a separate packet sequence.
        if (run_ > output_.size() - written_ || run_ > stride_ - (written_ % stride_)) {
          return outcome::fail({ errc::invalid_payload, field::packet, pages.state_.progress_.bit_offset_ });
        }
      }
    } else if (repeat_) {
      std::ranges::fill(output_.subspan(written_, run_), byte);
      written_ += run_;
      run_ = 0;
    } else {
      used = std::min(pages.input_.size(), run_);
      std::ranges::copy(pages.input_.first(used), output_.subspan(written_).begin());
      written_ += used;
      run_ -= used;
    }
    auto const consumed = pages.consume(used);
    if (auto const *bad = consumed.error_if()) { return outcome::fail(*bad); }
    return more();
  }

  auto codes(codec::step_io &pages) noexcept -> outcome
  {
    auto const position = pages.state_.progress_.bit_offset_ - held_;
    auto const width = width_ == 0 ? initial_width : width_;
    while (held_ < width) {
      if (pages.input_.empty()) { return pages.missing(errc::truncated_input, field::dictionary); }
      bits_ = (bits_ << octet) | std::to_integer<unsigned>(pages.input_.front());
      auto const consumed = pages.consume(1);
      if (auto const *bad = consumed.error_if()) { return outcome::fail(*bad); }
      held_ += octet;
    }
    held_ -= width;
    auto const code = bits_ >> held_;
    bits_ &= (1U << held_) - 1;
    if (code == clear_code) {
      dictionary_.reset(clear_code, 2);
      width_ = initial_width;
      return more();
    }
    if (width_ == 0) { return outcome::fail({ errc::invalid_payload, field::dictionary, position }); }
    if (code == end_code) {
      if (!pages.input_.empty() || !pages.state_.final_) {
        return outcome::fail({ errc::invalid_payload, field::end_of_stream, position });
      }
      return end();
    }
    if (dictionary_.next() >= lzw::code_count - 1) {
      return outcome::fail({ errc::invalid_payload, field::dictionary, position });
    }
    auto const expanded = dictionary_.expand(code, output_, written_, position);
    if (auto const *bad = expanded.error_if()) { return outcome::fail(*bad); }
    grow(width_, dictionary_.next());
    return more();
  }

  auto inflate(codec::step_io &pages) noexcept -> outcome
  {
    auto const step = inflater_.step(pages.input_, pages.state_.final_, output_.subspan(written_), 1);
    auto const child = inflater_.progress();
    written_ += child.written_;
    auto const consumed = pages.consume(child.consumed_);
    if (auto const *bad = consumed.error_if()) { return outcome::fail(*bad); }
    if (auto const *bad = step.error_if()) {
      if (bad->code_ == errc::output_limit_exceeded) {
        return outcome::fail({ errc::invalid_payload, field::plain_size });
      }
      return step;
    }
    if (*step.value_if() == step_status::need_output) {
      return outcome::fail({ errc::invalid_payload, field::plain_size });
    }
    return *step.value_if() == step_status::done ? end() : step;
  }

  auto advance(compression method, codec::step_io &pages) noexcept -> outcome
  {
    if (method == compression::packbits) { return packbits(pages); }
    if (method == compression::lzw) { return codes(pages); }
    if (compressed(method)) { return inflate(pages); }
    if (pages.input_.empty()) { return pages.state_.final_ ? end() : outcome::success(step_status::need_input); }
    auto const length = pages.input_.size();
    std::ranges::copy(pages.input_, output_.subspan(written_).begin());
    written_ += length;
    auto const consumed = pages.consume(length);
    if (auto const *bad = consumed.error_if()) { return outcome::fail(*bad); }
    return more();
  }
};
}// namespace dacoexec::detail::tiff
#endif
