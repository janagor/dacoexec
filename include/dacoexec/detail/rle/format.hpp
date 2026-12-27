//! Literal and repeat packet bounds.
#ifndef DACOEXEC_DETAIL_RLE_FORMAT_HPP
#define DACOEXEC_DETAIL_RLE_FORMAT_HPP
#include <cstddef>

namespace dacoexec::detail::rle {
inline constexpr std::size_t max_literals = 128;
inline constexpr std::size_t min_run = 3;
inline constexpr std::size_t max_run = 130;
inline constexpr std::size_t run_bias = max_literals - min_run;
}// namespace dacoexec::detail::rle
#endif
