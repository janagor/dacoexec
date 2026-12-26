//! LZ4 sequence constants.
#ifndef DACOEXEC_DETAIL_LZ4_FORMAT_HPP
#define DACOEXEC_DETAIL_LZ4_FORMAT_HPP
#include <cstddef>
#include <cstdint>
#include <limits>
#include <span>

namespace dacoexec::detail::lz4 {
inline constexpr std::size_t window = std::numeric_limits<std::uint16_t>::max();
inline constexpr std::size_t minimum_match = 4;
inline constexpr std::size_t last_literals = 5;
inline constexpr std::size_t match_margin = 12;
inline constexpr unsigned nibble_bits = 4;
inline constexpr std::size_t saturated = 15;
inline constexpr std::size_t continuation = 255;

using block = std::span<std::byte const>;

}// namespace dacoexec::detail::lz4
#endif
