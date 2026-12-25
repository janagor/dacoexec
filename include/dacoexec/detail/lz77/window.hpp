//! Sliding history for independent frames or a sequence of blocks.
#ifndef DACOEXEC_LZ77_WINDOW_HPP
#define DACOEXEC_LZ77_WINDOW_HPP

#include <array>
#include <cstddef>
#include <cstdint>
#include <dacoexec/result.hpp>
#include <span>

namespace dacoexec::detail::lz77 {
inline constexpr std::size_t window_size = 32768;
inline constexpr std::size_t min_length = 3;
inline constexpr std::size_t max_length = 258;

template<std::size_t window, std::size_t longest> class sliding_window
{
  std::array<std::byte, window> window_{};
  std::size_t next_ = 0;
  std::size_t available_ = 0;

public:
  void reset() noexcept
  {
    next_ = 0;
    available_ = 0;
  }

  void push(std::byte value) noexcept
  {
    std::span(window_).subspan(next_).front() = value;
    next_ = (next_ + 1) % window;
    if (available_ < window) { ++available_; }
  }

  [[nodiscard]] auto valid(std::size_t distance, std::size_t length, std::uint64_t remaining) const noexcept -> bool
  {
    return distance != 0 && distance <= available_ && length >= min_length && length <= longest && length <= remaining;
  }

  // Check before reading. Recompute the source after each push so an
  // overlapping match can copy its own prefix.
  template<class Emit>
  auto checked_copy(std::size_t distance, std::size_t length, std::uint64_t remaining, Emit emit) noexcept(
    noexcept(emit(std::byte{}))) -> result<void>
  {
    if (!valid(distance, length, remaining)) {
      return result<void>::fail({ errc::invalid_payload, field::match_distance });
    }
    for (std::size_t index = 0; index < length; ++index) {
      auto const value = std::span(window_).subspan((next_ + window - distance) % window).front();
      emit(value);
      push(value);
    }
    return result<void>::success();
  }
};

using inflate_window = sliding_window<window_size, max_length>;
}// namespace dacoexec::detail::lz77
#endif
