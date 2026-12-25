//! Sliding history for independent frames or a sequence of blocks.
#ifndef DACOEXEC_LZ77_HISTORY_HPP
#define DACOEXEC_LZ77_HISTORY_HPP

#include <array>
#include <cstddef>
#include <cstdint>
#include <dacoexec/detail/lz77/window.hpp>
#include <dacoexec/error.hpp>

namespace dacoexec::detail::lz77 {
template<std::size_t window, std::size_t longest> class bounded_history : public sliding_window<window, longest>
{
public:
  template<class Emit> auto copy(std::size_t distance, std::size_t length, std::uint64_t remaining, Emit emit) -> void
  {
    if (!this->checked_copy(distance, length, remaining, emit).has_value()) {
      throw exception(errc::invalid_payload, "Invalid LZ77 match");
    }
  }
};

using history = bounded_history<window_size, max_length>;
}// namespace dacoexec::detail::lz77
#endif
