//! One checked packet, resumable at any byte boundary.
#ifndef DACOEXEC_RLE_PACKET_READER_HPP
#define DACOEXEC_RLE_PACKET_READER_HPP

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <dacoexec/result.hpp>
#include <optional>
#include <span>

namespace dacoexec::detail::rle {
inline constexpr std::size_t max_literals = 128;
inline constexpr std::size_t min_run = 3;
inline constexpr std::size_t max_run = 130;
inline constexpr std::size_t run_bias = max_literals - min_run;

struct packet_reader
{
  std::size_t pending_ = 0;
  bool repeat_ = false;

  // body_left excludes the control byte, even if the caller's page extends
  // into the next frame. Validate the entire packet before expanding it.
  constexpr auto start(std::byte control,
    std::size_t body_left,
    std::size_t capacity,
    std::optional<std::uint64_t> position = std::nullopt) noexcept -> result<void>
  {
    auto const value = std::to_integer<std::size_t>(control);
    repeat_ = value >= max_literals;
    auto const length = repeat_ ? value - run_bias : value + 1;
    if ((repeat_ ? 1U : length) > body_left || length > capacity) {
      return result<void>::fail({ errc::invalid_payload, field::packet, position });
    }
    pending_ = length;
    return result<void>::success();
  }

  [[nodiscard]] constexpr auto required(std::size_t available) const noexcept -> std::size_t
  { return std::min(repeat_ ? 1U : pending_, available); }

  // The destination is private scratch with space for the validated packet.
  // Pass exactly required(available) bytes.
  constexpr auto expand(std::span<std::byte const> bytes, std::span<std::byte> destination) noexcept -> std::size_t
  {
    if (bytes.empty()) { return 0; }
    auto const count = repeat_ ? pending_ : bytes.size();
    if (repeat_) {
      std::ranges::fill(destination.first(count), bytes.front());
    } else {
      std::ranges::copy(bytes, destination.begin());
    }
    pending_ -= count;
    return count;
  }
};
}// namespace dacoexec::detail::rle
#endif
