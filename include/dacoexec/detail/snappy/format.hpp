//! Raw Snappy fields.
#ifndef DACOEXEC_DETAIL_SNAPPY_FORMAT_HPP
#define DACOEXEC_DETAIL_SNAPPY_FORMAT_HPP
#include <cstddef>
#include <span>

namespace dacoexec::detail::snappy {
using block = std::span<std::byte const>;
inline constexpr unsigned tag_bits = 2;
inline constexpr unsigned tag_mask = 3;
inline constexpr unsigned short_literal = 60;
inline constexpr unsigned short_offset = 2048;
inline constexpr unsigned short_copy = 11;
inline constexpr unsigned length_bits = 3;
inline constexpr unsigned max_copy = 64;
inline constexpr unsigned min_match = 4;
inline constexpr unsigned max_prefix = 5;
inline constexpr unsigned two_byte_max = 65535;

}// namespace dacoexec::detail::snappy
#endif
