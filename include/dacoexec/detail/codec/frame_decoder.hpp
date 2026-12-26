//! Checked byte-framed decoding and publication. Only scratch persists between calls.
#ifndef DACOEXEC_CODEC_FRAME_DECODER_HPP
#define DACOEXEC_CODEC_FRAME_DECODER_HPP

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <dacoexec/decoder.hpp>
#include <dacoexec/detail/codec/count.hpp>
#include <dacoexec/detail/codec/frame_header.hpp>
#include <dacoexec/detail/codec/native_fields.hpp>
#include <dacoexec/detail/codec/step.hpp>
#include <dacoexec/result.hpp>
#include <memory>
#include <span>

namespace dacoexec::detail::codec {
template<class Frame, native_signature magic, class Limits, auto minima = single_profile> class frame_decoder
{
  enum class stage : std::uint8_t { signature, header, body, verify, drain, eof };
  using outcome = step_result;
  session state_{};
  stage next_ = stage::signature;
  std::span<std::byte> scratch_;
  std::size_t capacity_ = 0;
  std::uint64_t limit_ = 0;
  std::array<std::byte, frame_header_size> header_{};
  std::size_t filled_ = 0;
  Frame frame_{};
  std::size_t drained_ = 0;

  [[nodiscard]] auto missing_field() const noexcept -> field
  {
    if (next_ == stage::signature) { return filled_ < 4 ? field::signature : field::reserved; }
    if (next_ == stage::body) { return frame_.missing_field(); }
    if (filled_ == 0) { return field::frame_tag; }
    if (filled_ < payload_field_offset) { return field::plain_size; }
    if (filled_ < crc_field_offset) { return field::payload_size; }
    return field::checksum;
  }

  auto accept_header(step_io &pages) noexcept -> result<void>
  {
    auto const size = next_ == stage::signature ? native_archive_size : frame_header_size;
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

      return check_signature(std::span(header_).template first<native_archive_size>(), magic);
    }

    auto &progress = state_.progress_;
    auto const parsed = checked_native_header<minima>(
      header_, { .limit_ = capacity_, .remaining_ = limit_ - progress.reserved_bytes_ }, progress.bit_offset_);
    if (auto const *error = parsed.error_if()) { return result<void>::fail(*error); }
    auto const &header = *parsed.value_if();
    if (header.kind_ == native_kind::end) {
      next_ = stage::eof;
    } else {
      progress.reserved_bytes_ += header.uncompressed_size_;// checked against remaining budget
      // Construct in place. A fixed dictionary can be much larger than
      // the rest of the session and need not be copyable.
      std::destroy_at(&frame_);
      std::construct_at(&frame_, header, progress.bit_offset_);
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
      auto const counted = advance_count(progress.frames_, 1, field::frame_count);
      if (!counted.has_value()) { return counted; }
      progress.verified_bytes_ = progress.decoded_bytes_;
      drained_ = 0;
      next_ = stage::drain;
    }
    return result<void>::success();
  }

  [[nodiscard]] auto awaits_input() const noexcept -> bool { return next_ != stage::body || !frame_.pending(); }

  auto advance_input(step_io &pages) noexcept -> result<void>
  {
    auto const status = next_ == stage::body ? frame_.expand(pages, scratch_) : accept_header(pages);
    if (status.has_value() && next_ == stage::body && frame_.left_ == 0 && !frame_.pending()) { next_ = stage::verify; }
    return status;
  }

  [[nodiscard]] auto finish_archive(step_io const &pages) const noexcept -> outcome
  {
    if (!pages.input_.empty()) {
      return outcome::fail({ errc::invalid_archive, field::end_of_stream, state_.progress_.bit_offset_ });
    }
    return outcome::success(state_.final_ ? step_status::done : step_status::need_input);
  }

  [[nodiscard]] auto missing_input() const noexcept -> outcome
  {
    if (!state_.final_) { return outcome::success(step_status::need_input); }
    // Staged reverse fields can lag behind prefetched bytes. Physical
    // truncation always names the first byte the caller could not supply.
    std::uint64_t end = 0;
    auto const checked = advance_bytes_as_bits(end, state_.progress_.input_bytes_);
    if (auto const *error = checked.error_if()) { return outcome::fail(*error); }
    return outcome::fail({ errc::truncated_archive, missing_field(), end });
  }

  auto run(step_io pages, work_quota work) noexcept -> outcome
  {
    while (work != 0) {
      --work;
      switch (next_) {
      case stage::signature:
      case stage::header:
      case stage::body: {
        if (pages.input_.empty() && awaits_input()) { return missing_input(); }
        auto const status = advance_input(pages);
        if (auto const *error = status.error_if()) { return outcome::fail(*error); }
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
        return finish_archive(pages);
      }
    }
    return outcome::success(step_status::yielded);
  }

public:
  using limits_type = Limits;

  frame_decoder() = default;
  frame_decoder(frame_decoder const &) = delete;
  auto operator=(frame_decoder const &) -> frame_decoder & = delete;
  frame_decoder(frame_decoder &&) = delete;
  auto operator=(frame_decoder &&) -> frame_decoder & = delete;
  ~frame_decoder() = default;

  //! Required bytes for both the plaintext and any codec workspace.
  //! An invalid frame limit returns zero and reset rejects that limit.
  [[nodiscard]] static constexpr auto workspace_size(std::size_t limit) noexcept -> std::size_t
  { return limit == 0 || limit > native_max_frame ? 0 : limit + Frame::extra_size(limit); }

  //! Borrow workspace exclusively until the next reset or terminal result.
  auto reset(Limits options, std::span<std::byte> workspace) noexcept -> result<void>
  {
    state_ = {};
    scratch_ = {};
    if (options.max_frame_size_ == 0 || options.max_frame_size_ > native_max_frame) {
      return result<void>::fail({ errc::invalid_argument, field::limits });
    }
    if (workspace.size() < workspace_size(options.max_frame_size_)) {
      return result<void>::fail({ errc::capacity_exceeded, field::workspace });
    }
    capacity_ = options.max_frame_size_;
    scratch_ = workspace.first(workspace_size(capacity_));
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

  // A snapshot must remain stable if the caller steps or resets the frame_decoder.
  // cppcheck-suppress returnByReference
  [[nodiscard]] auto progress() const noexcept -> decode_progress { return state_.progress_; }

  auto cancel() noexcept -> outcome
  {
    scratch_ = {};
    return state_.cancel();
  }
};
}// namespace dacoexec::detail::codec
#endif
