//! Shared BZh field widths and canonical code intervals.
#ifndef DACOEXEC_DETAIL_BZIP2_FORMAT_HPP
#define DACOEXEC_DETAIL_BZIP2_FORMAT_HPP

#include <array>
#include <cstddef>
#include <cstdint>
#include <dacoexec/detail/bzip2/common.hpp>
#include <dacoexec/result.hpp>
#include <span>

namespace dacoexec::detail::bzip2 {
inline constexpr std::uint64_t block_marker = 0x314159265359;
inline constexpr std::uint64_t end_marker = 0x177245385090;
inline constexpr unsigned marker_bits = 48;
inline constexpr unsigned crc_bits = 32;
inline constexpr unsigned primary_bits = 24;
inline constexpr unsigned map_width = 16;
inline constexpr unsigned table_bits = 3;
inline constexpr unsigned selector_bits = 15;
inline constexpr unsigned length_bits = 5;
inline constexpr unsigned max_length = 20;
inline constexpr unsigned min_tables = 2;
inline constexpr unsigned max_tables = 6;
inline constexpr std::size_t group_size = 50;
inline constexpr unsigned level_base = '0';

using lengths = std::array<unsigned, max_symbols>;
using intervals = std::array<unsigned, max_length + 1>;

// Codes of the same length occupy one contiguous interval. Store its
// first code and the corresponding index in length-then-symbol order.
struct canonical
{
  auto build(std::span<unsigned const> widths) noexcept -> result<void>
  {
    auto const invalid = result<void>::fail({ errc::invalid_payload, field::code_length });
    *this = {};
    if (widths.size() > max_symbols) { return invalid; }
    for (auto width : widths) {
      if (width == 0 || width > max_length) { return invalid; }
      ++count_.at(width);
    }
    unsigned offset = 0;
    unsigned next = 0;
    for (unsigned width = 1; width <= max_length; ++width) {
      next <<= 1U;
      first_.at(width) = next;
      offset_.at(width) = offset;
      next += count_.at(width);
      offset += count_.at(width);
      if (next > (1U << width)) { return invalid; }
    }
    if (next != (1U << max_length)) { return invalid; }
    return result<void>::success();
  }

  intervals first_{};
  intervals offset_{};
  intervals count_{};
};
}// namespace dacoexec::detail::bzip2
#endif
