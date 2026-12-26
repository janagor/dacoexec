//! \file
//! Golomb coding with truncated binary remainders and a positive divisor.

#ifndef DACOEXEC_INTEGER_CODING_GOLOMB_HPP
#define DACOEXEC_INTEGER_CODING_GOLOMB_HPP

#include <bit>
#include <cstdint>
#include <dacoexec/bit.hpp>
#include <dacoexec/detail/integer_coding/common.hpp>
#include <dacoexec/error.hpp>
#include <limits>
#include <stdexcept>

namespace dacoexec::detail::integer_coding {

/** Returns the encoded size; throws dacoexec::exception (errc::numeric_overflow) if it cannot fit uint64_t. */
[[nodiscard]] constexpr auto golomb_bit_length(std::uint64_t value, std::uint32_t divisor) -> std::uint64_t
{
  ::dacoexec::detail::integer_coding::validate_golomb(divisor);
  auto const width = static_cast<unsigned>(std::bit_width(divisor - 1U));
  auto const cutoff = (std::uint64_t{ 1 } << width) - divisor;
  auto const remainder_bits = value % divisor < cutoff ? width - 1U : width;
  auto const suffix_bits = std::uint64_t{ remainder_bits } + 1U;
  auto const quotient = value / divisor;
  if (quotient > std::numeric_limits<std::uint64_t>::max() - suffix_bits) {
    throw ::dacoexec::exception(
      ::dacoexec::errc::numeric_overflow, "dacoexec::detail::integer_coding Golomb size overflow");
  }
  return quotient + suffix_bits;
}

template<bit_output Writer> constexpr auto write_golomb(Writer &out, std::uint64_t value, std::uint32_t divisor) -> void
{
  ::dacoexec::detail::integer_coding::validate_golomb(divisor);
  ::dacoexec::detail::integer_coding::write_unary(out, value / divisor);
  auto const width = static_cast<unsigned>(std::bit_width(divisor - 1U));
  auto const cutoff = (std::uint64_t{ 1 } << width) - divisor;
  auto const remainder = value % divisor;
  if (remainder < cutoff) {
    ::dacoexec::detail::integer_coding::write_value(out, { .value_ = remainder, .bit_count_ = width - 1U });
  } else {
    ::dacoexec::detail::integer_coding::write_value(out, { .value_ = remainder + cutoff, .bit_count_ = width });
  }
}

}// namespace dacoexec::detail::integer_coding

#endif// DACOEXEC_INTEGER_CODING_GOLOMB_HPP
