//! RFC 1951 sections 3.2.5 and 3.2.7. Symbols and their low-bit extra fields.
#ifndef DACOEXEC_DEFLATE_CODES_HPP
#define DACOEXEC_DEFLATE_CODES_HPP

#include <algorithm>
#include <array>
#include <cstddef>
#include <dacoexec/detail/deflate/bits.hpp>
#include <dacoexec/detail/deflate/matches.hpp>
#include <dacoexec/error.hpp>
#include <iterator>

namespace dacoexec::detail::deflate {
struct match_code
{
  unsigned symbol_;
  unsigned extra_;
  unsigned width_;
};

template<std::size_t count> struct match_table : match_ranges<count>
{
  using match_ranges<count>::first_symbol_;
  using match_ranges<count>::maximum_;
  using match_ranges<count>::fields_;

  [[nodiscard]] constexpr auto encode(unsigned value) const -> match_code
  {
    if (value < fields_.front().base_ || value > maximum_) {
      throw exception(errc::invalid_argument, "DEFLATE match outside range");
    }
    auto const entry = std::prev(std::ranges::upper_bound(fields_, value, {}, &extra_field::base_));
    auto const index = static_cast<unsigned>(entry - fields_.begin());
    return { .symbol_ = first_symbol_ + index, .extra_ = value - entry->base_, .width_ = entry->width_ };
  }
};

inline constexpr match_table<29> lengths{ length_ranges };
inline constexpr match_table<30> distances{ distance_ranges };
}// namespace dacoexec::detail::deflate
#endif
