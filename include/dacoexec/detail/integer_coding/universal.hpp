//! \file
//! Positive uint64 Fibonacci and Elias omega codes.
#ifndef DACOEXEC_INTEGER_CODING_UNIVERSAL_HPP
#define DACOEXEC_INTEGER_CODING_UNIVERSAL_HPP

#include <array>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <dacoexec/bit.hpp>
#include <dacoexec/detail/integer_coding/common.hpp>
#include <dacoexec/error.hpp>
#include <limits>

namespace dacoexec::detail::integer_coding {

template<bit_output Writer> constexpr auto write_fibonacci(Writer &out, std::uint64_t value) -> void
{
  if (value == 0) { throw exception(errc::invalid_argument, "Fibonacci requires a positive integer"); }
  std::array<bool, weights.size()> digits{};
  std::size_t width = weights.size();
  while (weights.at(width - 1) > value) { --width; }
  for (auto i = width; i > 0; --i) {
    auto const weight = weights.at(i - 1);
    if (value >= weight) {
      digits.at(i - 1) = true;
      value -= weight;
    }
  }
  for (std::size_t i = 0; i < width; ++i) { out.write_bit(digits.at(i)); }
  out.write_bit(true);
}

template<bit_output Writer> constexpr auto write_omega(Writer &out, std::uint64_t value) -> void
{
  if (value == 0) { throw exception(errc::invalid_argument, "Omega requires a positive integer"); }
  // Longest chain of floor(log2) values is UINT64_MAX -> 63 -> 5 -> 2 -> 1.
  std::array<integer_bit_sequence, 4> chain{};
  std::size_t count = 0;
  while (value > 1) {
    auto const width = static_cast<unsigned>(std::bit_width(value));
    chain.at(count++) = { .value_ = value, .bit_count_ = width };
    value = width - 1;
  }
  while (count != 0) { write_value(out, chain.at(--count)); }
  out.write_bit(false);
}

}// namespace dacoexec::detail::integer_coding
#endif
