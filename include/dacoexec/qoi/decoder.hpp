//! Strict QOI decoding. All state, including the 64-slot cache, is fixed size.
#ifndef DACOEXEC_QOI_DECODER_HPP
#define DACOEXEC_QOI_DECODER_HPP
#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <dacoexec/decoder.hpp>
#include <dacoexec/detail/codec/step.hpp>
#include <dacoexec/detail/qoi/wire.hpp>// IWYU pragma: export
#include <span>

namespace dacoexec::qoi {
[[nodiscard]] inline auto inspect(std::span<std::byte const> prefix,
  limits const &policy = {},
  output requested = output::source) noexcept -> result<header>
{
  namespace wire = detail::qoi;
  using outcome = result<header>;
  if (requested > output::rgba) { return outcome::fail({ errc::invalid_argument, field::output }); }
  if (header_bytes > policy.max_input_bytes_) { return outcome::fail({ errc::input_limit_exceeded, field::input }); }
  if (prefix.size() < header_bytes) {
    return outcome::fail({ errc::truncated_input, field::input, prefix.size() * wire::octet });
  }
  if (!std::ranges::equal(prefix.first(wire::magic.size()), wire::magic)) {
    return outcome::fail({ errc::invalid_archive, field::signature, 0 });
  }
  auto const width = detail::support::read_be<std::uint32_t>(prefix.subspan<wire::width_position, 4>());
  auto const height = detail::support::read_be<std::uint32_t>(prefix.subspan<wire::height_position, 4>());
  if (width == 0 || height == 0) {
    return outcome::fail({ errc::invalid_archive,
      field::plain_size,
      (width == 0 ? wire::width_position : wire::height_position) * wire::octet });
  }
  auto const channels = std::to_integer<unsigned>(prefix.subspan(wire::channels_position).front());
  if (channels != 3 && channels != 4) {
    return outcome::fail({ errc::invalid_archive, field::method, wire::channels_position * wire::octet });
  }
  auto const space = static_cast<colorspace>(prefix.subspan(wire::space_position).front());
  if (space > colorspace::linear) {
    return outcome::fail({ errc::invalid_archive, field::flags, wire::space_position * wire::octet });
  }
  auto const source = channels == 4 ? image::order::rgba : image::order::rgb;
  auto order = source;
  if (requested == output::rgba) { order = image::order::rgba; }
  if (requested == output::rgb) { order = image::order::rgb; }
  image::layout const layout{ .width_ = width, .height_ = height, .order_ = order };
  auto const geometry = image::measure(layout, policy.image_);
  if (auto const *error = geometry.error_if()) { return outcome::fail(*error); }
  auto const count = geometry.value_if()->extent_;
  if (count > policy.max_output_bytes_) { return outcome::fail({ errc::output_limit_exceeded, field::output }); }
  return outcome::success({ .layout_ = layout, .source_order_ = source, .colorspace_ = space, .pixel_bytes_ = count });
}
}// namespace dacoexec::qoi

namespace dacoexec::detail::qoi {
class reader
{
  using outcome = codec::step_result;
  enum class stage : std::uint8_t { header, opcode, pixel_out, end, eof };
  codec::session state_{};
  dacoexec::qoi::limits policy_{};
  dacoexec::qoi::output requested_{};
  dacoexec::qoi::header info_{};
  stage next_ = stage::header;
  table cache_{};
  pixel previous_{};
  std::array<std::byte, dacoexec::qoi::header_bytes> fixed_{};
  std::size_t filled_{};
  std::size_t sent_{};
  unsigned channels_{};
  unsigned repeat_{};
  std::uint64_t remaining_{};

  static auto more() noexcept -> outcome { return outcome::success(step_status::yielded); }

  auto begin() noexcept -> outcome
  {
    auto const parsed = dacoexec::qoi::inspect(fixed_, policy_, requested_);
    if (auto const *error = parsed.error_if()) { return outcome::fail(*error); }
    info_ = *parsed.value_if();
    channels_ = image::channels(info_.layout_.order_);
    remaining_ = info_.pixel_bytes_ / channels_;
    state_.progress_.reserved_bytes_ = info_.pixel_bytes_;
    next_ = stage::opcode;
    return more();
  }

  void delta(unsigned tag) noexcept
  {
    auto const add = [](std::uint8_t value, unsigned biased, unsigned bias) noexcept -> std::uint8_t {
      return static_cast<std::uint8_t>(value + biased - bias);
    };
    if (tag < luma) {
      previous_.red_ = add(previous_.red_, (tag >> nibble) & diff_mask, diff_bias);
      previous_.green_ = add(previous_.green_, (tag >> 2U) & diff_mask, diff_bias);
      previous_.blue_ = add(previous_.blue_, tag & diff_mask, diff_bias);
    } else {
      auto const second = std::to_integer<unsigned>(fixed_.at(1));
      auto const green = tag - luma;
      previous_.red_ = add(previous_.red_, green + (second >> nibble), luma_bias + relative_bias);
      previous_.green_ = add(previous_.green_, green, luma_bias);
      previous_.blue_ = add(previous_.blue_, green + (second & nibble_mask), luma_bias + relative_bias);
    }
  }

  auto opcode() noexcept -> outcome
  {
    auto const tag = std::to_integer<unsigned>(fixed_.front());
    repeat_ = 1;
    if (tag >= rgb) {
      previous_ = read_color(bytes(fixed_).subspan(1, size(tag) - 1), previous_.alpha_);
    } else if (tag >= run) {
      repeat_ = tag - run + 1;
    } else if (tag >= diff) {
      delta(tag);
    } else {
      previous_ = cache_.at(tag);
    }
    if (repeat_ > remaining_) {
      return outcome::fail({ errc::invalid_payload, field::packet, state_.progress_.bit_offset_ - octet });
    }
    // Even RGB output must retain the true alpha for hashing and later hits.
    cache_.at(slot(previous_)) = previous_;
    remaining_ -= repeat_;
    state_.progress_.decoded_bytes_ += std::uint64_t{ repeat_ } * channels_;
    ++state_.progress_.blocks_;
    next_ = stage::pixel_out;
    return more();
  }

  auto framing(codec::step_io &pages) noexcept -> outcome
  {
    if (pages.input_.empty()) { return pages.missing(errc::truncated_input, field::input); }
    auto length = next_ == stage::header ? fixed_.size() : marker.size();
    if (next_ == stage::opcode) {
      auto const tag = filled_ == 0 ? pages.input_.front() : fixed_.front();
      length = size(std::to_integer<unsigned>(tag));
    }
    auto const count = std::min(length - filled_, pages.input_.size());
    std::ranges::copy(pages.input_.first(count), page(fixed_).subspan(filled_).begin());
    auto const consumed = pages.consume(count);
    if (auto const *error = consumed.error_if()) { return outcome::fail(*error); }
    filled_ += count;
    if (filled_ != length) { return more(); }
    filled_ = 0;
    if (next_ == stage::header) { return begin(); }
    if (next_ == stage::opcode) { return opcode(); }
    if (!std::ranges::equal(bytes(fixed_).first(marker.size()), marker)) {
      return outcome::fail(
        { errc::invalid_archive, field::end_of_stream, state_.progress_.bit_offset_ - (marker.size() * octet) });
    }
    next_ = stage::eof;
    return more();
  }

  auto transfer(codec::step_io &pages) noexcept -> outcome
  {
    if (pages.output_.empty()) { return outcome::success(step_status::need_output); }
    auto const color = components(previous_);
    auto const drained = pages.drain(bytes(color).first(channels_).subspan(sent_));
    if (auto const *error = drained.error_if()) { return outcome::fail(*error); }
    sent_ += *drained.value_if();
    if (sent_ == channels_) {
      sent_ = 0;
      if (--repeat_ == 0) { next_ = remaining_ == 0 ? stage::end : stage::opcode; }
    }
    return more();
  }

  auto advance(codec::step_io &pages) noexcept -> outcome
  {
    if (next_ == stage::pixel_out) { return transfer(pages); }
    if (next_ != stage::eof) { return framing(pages); }
    if (!pages.input_.empty()) {
      return outcome::fail({ errc::invalid_archive, field::end_of_stream, state_.progress_.bit_offset_ });
    }
    if (!state_.final_) { return outcome::success(step_status::need_input); }
    state_.progress_.verified_bytes_ = info_.pixel_bytes_;
    state_.progress_.frames_ = 1;
    return outcome::success(step_status::done);
  }

public:
  auto reset(dacoexec::qoi::limits const &policy = {},
    dacoexec::qoi::output requested = dacoexec::qoi::output::source) noexcept -> result<void>
  {
    state_.reset();
    if (requested > dacoexec::qoi::output::rgba) {
      state_.active_ = false;
      return result<void>::fail({ errc::invalid_argument, field::output });
    }
    policy_ = policy;
    requested_ = requested;
    info_ = {};
    next_ = stage::header;
    cache_.fill(pixel{ .alpha_ = 0 });
    previous_ = {};
    filled_ = sent_ = 0;
    remaining_ = repeat_ = channels_ = 0;
    return result<void>::success();
  }

  auto step(bytes input, bool final, page output, work_quota work) noexcept -> outcome
  {
    auto const started = state_.begin(input.size(), final, work);
    if (auto const *error = started.error_if()) { return outcome::fail(*error); }
    if (input.size() > policy_.max_input_bytes_ - state_.progress_.input_bytes_) {
      return state_.finish(outcome::fail({ errc::input_limit_exceeded, field::input }));
    }
    codec::step_io pages{ .state_ = state_, .input_ = input, .output_ = output };
    while (work-- != 0) {
      auto const status = advance(pages);
      if (!status.has_value() || *status.value_if() != step_status::yielded) { return state_.finish(status); }
    }
    return more();
  }

  auto cancel() noexcept -> outcome { return state_.cancel(); }

  // cppcheck-suppress returnByReference
  [[nodiscard]] auto progress() const noexcept -> decode_progress { return state_.progress_; }

  [[nodiscard]] auto info() const noexcept -> dacoexec::qoi::header const & { return info_; }
};
}// namespace dacoexec::detail::qoi

namespace dacoexec::qoi {
inline constexpr unsigned decoder_revision = 1;
using decoder = detail::qoi::reader;
}// namespace dacoexec::qoi
#endif
