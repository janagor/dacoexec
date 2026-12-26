//! Raw LZF control fields.
#ifndef DACOEXEC_DETAIL_LZF_FORMAT_HPP
#define DACOEXEC_DETAIL_LZF_FORMAT_HPP
#include <cstddef>

namespace dacoexec::detail::lzf {
inline constexpr std::size_t window = 8192;
inline constexpr std::size_t longest = 264;
inline constexpr unsigned low_bits = 8;
inline constexpr unsigned length_shift = 5;
inline constexpr std::size_t literal_limit = 1U << length_shift;
inline constexpr std::size_t extended = 7;

}// namespace dacoexec::detail::lzf
#endif
