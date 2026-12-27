//! Shared grouped-token field widths and flag polarity.
#ifndef DACOEXEC_DETAIL_LZSS_PROFILE_HPP
#define DACOEXEC_DETAIL_LZSS_PROFILE_HPP
#include <cstddef>
#include <cstdint>
#include <dacoexec/detail/lz77/window.hpp>

namespace dacoexec::detail::lzss {
struct wire_profile
{
  static constexpr unsigned distance_bits = 12;
  static constexpr std::size_t window = 1U << distance_bits;
  static constexpr std::size_t longest = 18;
  static constexpr auto width = sizeof(std::uint16_t);
  static constexpr bool literal_flag = true;
};
}// namespace dacoexec::detail::lzss
#endif
