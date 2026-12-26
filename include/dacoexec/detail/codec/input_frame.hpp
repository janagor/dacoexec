//! RAW or codec-specific expansion into private plaintext, followed by bounded verification.
#ifndef DACOEXEC_CODEC_INPUT_FRAME_HPP
#define DACOEXEC_CODEC_INPUT_FRAME_HPP
#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <dacoexec/detail/codec/frame_check.hpp>
#include <dacoexec/detail/codec/frame_header.hpp>
#include <dacoexec/detail/codec/native_fields.hpp>
#include <dacoexec/detail/codec/step.hpp>
#include <dacoexec/detail/support/byte.hpp>
#include <dacoexec/result.hpp>
#include <optional>
#include <span>
#include <utility>

namespace dacoexec::detail::codec {
// Construct only after checking the header and reserving the full output.
// No caller input addresses are stored here.
template<class Payload> struct input_frame
{
  native_header header_;
  std::uint64_t body_start_ = 0;
  std::size_t left_ = header_.payload_size_;
  std::size_t produced_ = 0;
  std::size_t checked_ = 0;
  // Keep the storage inline. RAW frames and the initial empty frame
  // never construct dictionaries, probability models or entropy tables.
  std::optional<Payload> payload_ = header_.kind_ != native_kind::raw && header_.kind_ != native_kind::end
                                      ? std::optional<Payload>{ std::in_place }
                                      : std::nullopt;
  frame_check check_{};

  [[nodiscard]] static constexpr auto extra_size(std::size_t limit) noexcept -> std::size_t
  {
    if constexpr (requires { Payload::extra_size(limit); }) { return Payload::extra_size(limit); }
    return 0;
  }

  [[nodiscard]] auto missing_field() const noexcept -> field
  {
    if (!payload_) { return field::body; }
    if constexpr (requires { payload_->missing_field(header_.kind_); }) {
      return payload_->missing_field(header_.kind_);
    } else {
      return payload_->missing_field();
    }
  }

  // A phrase already read from the wire can need multiple copy units.
  [[nodiscard]] auto pending() const noexcept -> bool
  {
    if constexpr (requires { payload_->pending(); }) { return payload_ && payload_->pending(); }
    return false;
  }

  // Caller supplies a nonempty page unless a private copy is pending.
  auto expand(step_io &pages, std::span<std::byte> scratch) noexcept -> result<void>
  {
    auto const previous = produced_;
    auto status = result<void>::success();
    if (!payload_) {
      auto const count = std::min({ left_, pages.input_.size(), step_slice });
      auto const bytes = pages.input_.first(count);
      auto const moved = pages.consume(count);
      if (!moved.has_value()) { return moved; }
      std::ranges::copy(bytes, scratch.subspan(produced_).begin());
      left_ -= count;
      produced_ += count;
    } else if constexpr (requires { Payload::extra_size(scratch.size()); }) {
      auto const size = header_.uncompressed_size_;
      status = payload_->expand(*this, pages, scratch.first(size), scratch.subspan(size));
    } else {
      status = payload_->expand(*this, pages, scratch.first(header_.uncompressed_size_));
    }
    // The full size was reserved before reading metadata or payload.
    // Count symbols completed before an error in the same transition.
    pages.state_.progress_.decoded_bytes_ += produced_ - previous;
    if (!status.has_value()) { return status; }
    if (left_ == 0 && !pending() && produced_ != header_.uncompressed_size_) {
      constexpr auto distance = (frame_header_size - size_field_offset) * support::bits_per_byte;
      return result<void>::fail({ errc::invalid_payload, field::plain_size, body_start_ - distance });
    }
    return result<void>::success();
  }

  // Verify at most one slice. Only a successful true result permits drain.
  auto verify(std::span<std::byte const> scratch) noexcept -> result<bool>
  {
    auto const count = std::min(produced_ - checked_, step_slice);
    check_.extend(scratch.subspan(checked_, count));
    checked_ += count;
    if (checked_ != produced_) { return result<bool>::success(false); }
    constexpr auto distance = (frame_header_size - crc_field_offset) * support::bits_per_byte;
    auto const status = check_.verify(header_.crc32_, body_start_ - distance);
    if (auto const *error = status.error_if()) { return result<bool>::fail(*error); }
    return result<bool>::success(true);
  }
};
}// namespace dacoexec::detail::codec
#endif
