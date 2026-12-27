//! Shared grouped-token field widths and flag polarity.
#ifndef DACOEXEC_DETAIL_LZ77_PROFILE_HPP
#define DACOEXEC_DETAIL_LZ77_PROFILE_HPP
#include <cstddef>
#include <cstdint>
#include <dacoexec/detail/lz77/window.hpp>

namespace dacoexec::detail::lz77 {
struct wire_profile
{
  static constexpr auto window = window_size;
  static constexpr auto longest = max_length;
  static constexpr auto width = sizeof(std::uint16_t) + 1;
  static constexpr bool literal_flag = false;
};
}// namespace dacoexec::detail::lz77
#endif
