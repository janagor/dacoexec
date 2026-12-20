//! Sliding history for independent frames or a sequence of blocks.
#ifndef DACOEXEC_LZ77_HISTORY_HPP
#define DACOEXEC_LZ77_HISTORY_HPP

#include <array>
#include <cstddef>
#include <cstdint>
#include <dacoexec/detail/lz77/matcher.hpp>
#include <dacoexec/error.hpp>

namespace dacoexec::detail::lz77 {
template<std::size_t window, std::size_t longest> class bounded_history
{
  std::array<std::byte, window> window_{};
  std::size_t next_ = 0;
  std::size_t available_ = 0;

public:
  auto push(std::byte value) -> void
  {
    window_.at(next_) = value;
    next_ = (next_ + 1) % window;
    if (available_ < window) { ++available_; }
  }

  template<class Emit> auto copy(std::size_t distance, std::size_t length, std::uint64_t remaining, Emit emit) -> void
  {
    if (distance == 0 || distance > available_ || length < min_length || length > longest || length > remaining) {
      throw exception(errc::invalid_payload, "Invalid LZ77 match");
    }
    for (std::size_t i = 0; i < length; ++i) {
      // Recompute the source after each push so a match can copy its own prefix.
      auto const value = window_.at((next_ + window - distance) % window);
      emit(value);
      push(value);
    }
  }
};

using history = bounded_history<window_size, max_length>;
}// namespace dacoexec::detail::lz77

#endif// DACOEXEC_LZ77_HISTORY_HPP
