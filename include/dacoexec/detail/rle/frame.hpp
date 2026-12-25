//! DRL1 expansion into private plaintext, followed by bounded verification.
#ifndef DACOEXEC_RLE_FRAME_HPP
#define DACOEXEC_RLE_FRAME_HPP
#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <dacoexec/detail/codec/frame_check.hpp>
#include <dacoexec/detail/codec/native_fields.hpp>
#include <dacoexec/detail/codec/step.hpp>
#include <dacoexec/detail/rle/packet_reader.hpp>
#include <dacoexec/detail/support/byte.hpp>
#include <dacoexec/result.hpp>
#include <span>

namespace dacoexec::detail::rle {
// Construct only after checking the header and reserving the full output.
// No body bytes or caller input addresses are stored here.
struct frame
{
  codec::native_header header_;
  std::uint64_t body_start_;
  std::size_t left_ = header_.payload_size_;
  std::size_t produced_ = 0;
  std::size_t checked_ = 0;
  packet_reader packet_{};
  codec::frame_check check_{};

  // Caller supplies a nonempty page and the full declared scratch.
  auto expand(codec::step_io &pages, std::span<std::byte> scratch) noexcept -> result<void>
  {
    auto &progress = pages.state_.progress_;
    auto const raw = header_.kind_ == codec::native_kind::raw;
    if (!raw && packet_.pending_ == 0) {
      auto const control = pages.input_.front();
      auto const position = progress.bit_offset_;
      auto const moved = pages.consume(1);
      if (!moved.has_value()) { return moved; }
      --left_;
      auto const parsed = packet_.start(control, left_, header_.uncompressed_size_ - produced_, position);
      if (!parsed.has_value() || pages.input_.empty()) { return parsed; }
    }

    auto const count =
      raw ? std::min({ left_, pages.input_.size(), codec::step_slice }) : packet_.required(pages.input_.size());
    auto const bytes = pages.input_.first(count);
    auto const moved = pages.consume(count);
    if (!moved.has_value()) { return moved; }
    left_ -= count;
    auto destination = scratch.subspan(produced_);
    if (raw) { std::ranges::copy(bytes, destination.begin()); }
    auto const written = raw ? count : packet_.expand(bytes, destination);
    produced_ += written;
    progress.decoded_bytes_ += written;// Bounded by reserved_bytes_.
    if (left_ == 0 && produced_ != header_.uncompressed_size_) {
      constexpr auto distance = (codec::frame_header_size - codec::size_field_offset) * support::bits_per_byte;
      return result<void>::fail({ errc::invalid_payload, field::plain_size, body_start_ - distance });
    }
    return result<void>::success();
  }

  // Verify at most one slice. Only a successful true result permits drain.
  auto verify(std::span<std::byte const> scratch) noexcept -> result<bool>
  {
    auto const count = std::min(produced_ - checked_, codec::step_slice);
    check_.extend(scratch.subspan(checked_, count));
    checked_ += count;
    if (checked_ != produced_) { return result<bool>::success(false); }
    constexpr auto distance = (codec::frame_header_size - codec::crc_field_offset) * support::bits_per_byte;
    auto const status = check_.verify(header_.crc32_, body_start_ - distance);
    if (auto const *error = status.error_if()) { return result<bool>::fail(*error); }
    return result<bool>::success(true);
  }
};
}// namespace dacoexec::detail::rle
#endif
