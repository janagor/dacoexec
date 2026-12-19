//! RFC 1951 sections 3.2.5 and 3.2.7. Symbols and their low-bit extra fields.
#ifndef DACOEXEC_DEFLATE_CODES_HPP
#define DACOEXEC_DEFLATE_CODES_HPP

#include <algorithm>
#include <array>
#include <cstddef>
#include <dacoexec/detail/deflate/bits.hpp>
#include <dacoexec/error.hpp>
#include <iterator>

namespace dacoexec::detail::deflate {
inline constexpr unsigned end_of_block = 256;
inline constexpr unsigned literal_count = 288;
inline constexpr unsigned distance_count = 32;
inline constexpr unsigned code_length_count = 19;
inline constexpr std::array<unsigned, code_length_count>
  code_length_order{ 16, 17, 18, 0, 8, 7, 9, 6, 10, 5, 11, 4, 12, 3, 13, 2, 14, 1, 15 };

struct match_code
{
  unsigned symbol_;
  unsigned extra_;
  unsigned width_;
};

struct extra_field
{
  unsigned base_;
  unsigned width_;
};

template<std::size_t count> struct match_table
{
  unsigned first_symbol_;
  unsigned maximum_;
  std::array<extra_field, count> fields_;

  [[nodiscard]] constexpr auto symbol_limit() const noexcept -> unsigned { return first_symbol_ + count; }

  [[nodiscard]] constexpr auto encode(unsigned value) const -> match_code
  {
    if (value < fields_.front().base_ || value > maximum_) {
      throw exception(errc::invalid_argument, "DEFLATE match outside range");
    }
    auto const entry = std::prev(std::ranges::upper_bound(fields_, value, {}, &extra_field::base_));
    auto const index = static_cast<unsigned>(entry - fields_.begin());
    return { .symbol_ = first_symbol_ + index, .extra_ = value - entry->base_, .width_ = entry->width_ };
  }

  template<class R> [[nodiscard]] auto decode(unsigned symbol, bit_reader<R> &input) const -> unsigned
  {
    if (symbol < first_symbol_ || symbol >= symbol_limit()) {
      throw exception(errc::invalid_payload, "Invalid DEFLATE match symbol");
    }
    auto const index = symbol - first_symbol_;
    auto const field = fields_.at(index);
    auto const value = field.base_ + input.read(field.width_);
    // Symbol 284 spans 227..257. Only 285 represents 258 in the RFC table.
    if (index + 1 < count && value >= fields_.at(index + 1).base_) {
      throw exception(errc::invalid_payload, "Invalid DEFLATE length extension");
    }
    return value;
  }
};

inline constexpr match_table<29> lengths{ .first_symbol_ = 257,
  .maximum_ = 258,
  .fields_ = { { { .base_ = 3, .width_ = 0 },
    { .base_ = 4, .width_ = 0 },
    { .base_ = 5, .width_ = 0 },
    { .base_ = 6, .width_ = 0 },
    { .base_ = 7, .width_ = 0 },
    { .base_ = 8, .width_ = 0 },
    { .base_ = 9, .width_ = 0 },
    { .base_ = 10, .width_ = 0 },
    { .base_ = 11, .width_ = 1 },
    { .base_ = 13, .width_ = 1 },
    { .base_ = 15, .width_ = 1 },
    { .base_ = 17, .width_ = 1 },
    { .base_ = 19, .width_ = 2 },
    { .base_ = 23, .width_ = 2 },
    { .base_ = 27, .width_ = 2 },
    { .base_ = 31, .width_ = 2 },
    { .base_ = 35, .width_ = 3 },
    { .base_ = 43, .width_ = 3 },
    { .base_ = 51, .width_ = 3 },
    { .base_ = 59, .width_ = 3 },
    { .base_ = 67, .width_ = 4 },
    { .base_ = 83, .width_ = 4 },
    { .base_ = 99, .width_ = 4 },
    { .base_ = 115, .width_ = 4 },
    { .base_ = 131, .width_ = 5 },
    { .base_ = 163, .width_ = 5 },
    { .base_ = 195, .width_ = 5 },
    { .base_ = 227, .width_ = 5 },
    { .base_ = 258, .width_ = 0 } } } };

inline constexpr match_table<30> distances{ .first_symbol_ = 0,
  .maximum_ = 32768,
  .fields_ = { { { .base_ = 1, .width_ = 0 },
    { .base_ = 2, .width_ = 0 },
    { .base_ = 3, .width_ = 0 },
    { .base_ = 4, .width_ = 0 },
    { .base_ = 5, .width_ = 1 },
    { .base_ = 7, .width_ = 1 },
    { .base_ = 9, .width_ = 2 },
    { .base_ = 13, .width_ = 2 },
    { .base_ = 17, .width_ = 3 },
    { .base_ = 25, .width_ = 3 },
    { .base_ = 33, .width_ = 4 },
    { .base_ = 49, .width_ = 4 },
    { .base_ = 65, .width_ = 5 },
    { .base_ = 97, .width_ = 5 },
    { .base_ = 129, .width_ = 6 },
    { .base_ = 193, .width_ = 6 },
    { .base_ = 257, .width_ = 7 },
    { .base_ = 385, .width_ = 7 },
    { .base_ = 513, .width_ = 8 },
    { .base_ = 769, .width_ = 8 },
    { .base_ = 1025, .width_ = 9 },
    { .base_ = 1537, .width_ = 9 },
    { .base_ = 2049, .width_ = 10 },
    { .base_ = 3073, .width_ = 10 },
    { .base_ = 4097, .width_ = 11 },
    { .base_ = 6145, .width_ = 11 },
    { .base_ = 8193, .width_ = 12 },
    { .base_ = 12289, .width_ = 12 },
    { .base_ = 16385, .width_ = 13 },
    { .base_ = 24577, .width_ = 13 } } } };
}// namespace dacoexec::detail::deflate
#endif// DACOEXEC_DEFLATE_CODES_HPP
