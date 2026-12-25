//! DRL1 state machine. Only scratch persists between calls.
#ifndef DACOEXEC_RLE_DECODER_HPP
#define DACOEXEC_RLE_DECODER_HPP

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <dacoexec/decoder.hpp>
#include <dacoexec/detail/codec/count.hpp>
#include <dacoexec/detail/codec/frame_header.hpp>
#include <dacoexec/detail/codec/native_fields.hpp>
#include <dacoexec/detail/codec/step.hpp>
#include <dacoexec/detail/rle/frame.hpp>
#include <dacoexec/result.hpp>
#include <limits>
#include <span>

namespace dacoexec::rle {
inline constexpr unsigned decoder_revision = 1;

struct limits
{
  std::size_t max_frame_size_ = detail::codec::native_max_frame;
  std::uint64_t max_output_bytes_ = std::numeric_limits<std::uint64_t>::max();
};

//! One single-owner decoder. See docs/rle.md for the span and lifetime contract.
class decoder
{
  enum class stage : std::uint8_t { signature, header, body, verify, drain, eof };
  using outcome = detail::codec::step_result;
  detail::codec::session state_{};
  stage next_ = stage::signature;
  std::span<std::byte> scratch_;
  std::uint64_t limit_ = 0;
  std::array<std::byte, detail::codec::frame_header_size> header_{};
  std::size_t filled_ = 0;
  detail::rle::frame frame_{};
  std::size_t drained_ = 0;

  [[nodiscard]] auto missing_field() const noexcept -> field
  {
    if (next_ == stage::signature) { return filled_ < 4 ? field::signature : field::reserved; }
    if (next_ == stage::body) { return field::body; }
    if (filled_ == 0) { return field::frame_tag; }
    if (filled_ < detail::codec::payload_field_offset) { return field::plain_size; }
    if (filled_ < detail::codec::crc_field_offset) { return field::payload_size; }
    return field::checksum;
  }

  auto accept_header(detail::codec::step_io &pages) noexcept -> result<void>
  {
    auto const size = next_ == stage::signature ? detail::codec::native_archive_size : detail::codec::frame_header_size;
    auto const count = std::min(pages.input_.size(), size - filled_);
    auto const part = pages.input_.first(count);
    auto const moved = pages.consume(count);
    if (!moved.has_value()) { return moved; }
    std::ranges::copy(part, std::span(header_).subspan(filled_).begin());
    filled_ += count;
    if (filled_ != size) { return result<void>::success(); }
    filled_ = 0;
    if (next_ == stage::signature) {
      next_ = stage::header;
      constexpr auto signature = detail::codec::native_magic<std::array{ 'D', 'R', 'L', '1' }>;
      return detail::codec::check_signature(std::span(header_).first<detail::codec::native_archive_size>(), signature);
    }

    auto &progress = state_.progress_;
    auto const parsed = detail::codec::checked_native_header<false>(
      header_, { .limit_ = scratch_.size(), .remaining_ = limit_ - progress.reserved_bytes_ }, progress.bit_offset_);
    if (auto const *error = parsed.error_if()) { return result<void>::fail(*error); }
    auto const &header = *parsed.value_if();
    if (header.kind_ == detail::codec::native_kind::end) {
      next_ = stage::eof;
    } else {
      progress.reserved_bytes_ += header.uncompressed_size_;// checked against remaining budget
      frame_ = detail::rle::frame{ .header_ = header, .body_start_ = progress.bit_offset_ };
      next_ = stage::body;
    }
    return result<void>::success();
  }

  auto verify() noexcept -> result<void>
  {
    auto const verified = frame_.verify(scratch_);
    if (auto const *error = verified.error_if()) { return result<void>::fail(*error); }
    if (*verified.value_if()) {
      auto &progress = state_.progress_;
      auto const counted = detail::codec::advance_count(progress.frames_, 1, field::frame_count);
      if (!counted.has_value()) { return counted; }
      progress.verified_bytes_ = progress.decoded_bytes_;
      drained_ = 0;
      next_ = stage::drain;
    }
    return result<void>::success();
  }

  auto run(detail::codec::step_io pages, work_quota work) noexcept -> outcome
  {
    while (work != 0) {
      --work;
      switch (next_) {
      case stage::signature:
      case stage::header:
      case stage::body: {
        if (pages.input_.empty()) { return pages.missing(errc::truncated_archive, missing_field()); }
        auto const status = next_ == stage::body ? frame_.expand(pages, scratch_) : accept_header(pages);
        if (auto const *error = status.error_if()) { return outcome::fail(*error); }
        if (next_ == stage::body && frame_.left_ == 0) { next_ = stage::verify; }
        break;
      }
      case stage::verify: {
        auto const status = verify();
        if (auto const *error = status.error_if()) { return outcome::fail(*error); }
        break;
      }
      case stage::drain: {
        if (pages.output_.empty()) { return outcome::success(step_status::need_output); }
        auto const written = pages.drain(scratch_.first(frame_.produced_).subspan(drained_));
        if (auto const *error = written.error_if()) { return outcome::fail(*error); }
        drained_ += *written.value_if();
        if (drained_ == frame_.produced_) { next_ = stage::header; }
        break;
      }
      case stage::eof:
        if (!pages.input_.empty()) {
          return outcome::fail({ errc::invalid_archive, field::end_of_stream, state_.progress_.bit_offset_ });
        }
        return outcome::success(state_.final_ ? step_status::done : step_status::need_input);
      }
    }
    return outcome::success(step_status::yielded);
  }

public:
  decoder() = default;
  decoder(decoder const &) = delete;
  auto operator=(decoder const &) -> decoder & = delete;
  decoder(decoder &&) = delete;
  auto operator=(decoder &&) -> decoder & = delete;
  ~decoder() = default;

  //! Borrow workspace exclusively until the next reset or terminal result.
  auto reset(limits options, std::span<std::byte> workspace) noexcept -> result<void>
  {
    state_ = {};
    scratch_ = {};
    if (options.max_frame_size_ == 0 || options.max_frame_size_ > detail::codec::native_max_frame) {
      return result<void>::fail({ errc::invalid_argument, field::limits });
    }
    if (workspace.size() < options.max_frame_size_) {
      return result<void>::fail({ errc::capacity_exceeded, field::workspace });
    }
    scratch_ = workspace.first(options.max_frame_size_);
    limit_ = options.max_output_bytes_;
    next_ = stage::signature;
    filled_ = 0;
    state_.reset();
    return result<void>::success();
  }

  //! Pass disjoint spans for one call. Resubmit the unconsumed suffix and keep final sticky.
  auto step(std::span<std::byte const> input, bool final, std::span<std::byte> output, work_quota work) noexcept
    -> outcome
  {
    auto const started = state_.begin(input.size(), final, work);
    if (auto const *error = started.error_if()) {
      scratch_ = {};
      return outcome::fail(*error);
    }
    auto const status = state_.finish(run({ .state_ = state_, .input_ = input, .output_ = output }, work));
    if (!state_.active_) { scratch_ = {}; }
    return status;
  }

  // A snapshot must remain stable if the caller steps or resets the decoder.
  // cppcheck-suppress returnByReference
  [[nodiscard]] auto progress() const noexcept -> decode_progress { return state_.progress_; }

  auto cancel() noexcept -> outcome
  {
    scratch_ = {};
    return state_.cancel();
  }
};
}// namespace dacoexec::rle
#endif
