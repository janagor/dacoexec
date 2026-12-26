//! DLW1 uses fixed 12-bit codes, initially one code per literal.
#ifndef DACOEXEC_LZW_LIMITS_HPP
#define DACOEXEC_LZW_LIMITS_HPP
#include <cstddef>

namespace dacoexec::detail::lzw {
inline constexpr unsigned code_width = 12;
inline constexpr std::size_t code_count = 1U << code_width;
inline constexpr std::size_t literal_count = 256;
inline constexpr auto extension_count = code_count - literal_count;
}// namespace dacoexec::detail::lzw
#endif
