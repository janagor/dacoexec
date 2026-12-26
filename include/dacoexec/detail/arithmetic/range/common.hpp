//! \file
//! Shared constants and argument checks for the byte-oriented range engine.
#ifndef DACOEXEC_ARITHMETIC_RANGE_COMMON_HPP
#define DACOEXEC_ARITHMETIC_RANGE_COMMON_HPP

#include <cstdint>
#include <dacoexec/detail/arithmetic/range/parameters.hpp>
#include <dacoexec/error.hpp>

namespace dacoexec::detail::arithmetic {
inline void validate_range_total(std::uint32_t total)
{
  if (!valid_total(total)) {
    throw ::dacoexec::exception(::dacoexec::errc::invalid_argument, "Range total must be in [1, 2^24]");
  }
}

inline void validate_range_interval(std::uint32_t cumulative, std::uint32_t frequency, std::uint32_t total)
{
  validate_range_total(total);
  if (!valid_interval(cumulative, frequency, total)) {
    throw ::dacoexec::exception(::dacoexec::errc::invalid_argument, "Invalid range symbol interval");
  }
}
}// namespace dacoexec::detail::arithmetic
#endif// DACOEXEC_ARITHMETIC_RANGE_COMMON_HPP
