//! Checked reads on the shared bounded MSB cursor.
#ifndef DACOEXEC_INTEGER_CODING_READ_HPP
#define DACOEXEC_INTEGER_CODING_READ_HPP
#include <bit>
#include <cstddef>
#include <cstdint>
#include <dacoexec/detail/bit/input.hpp>
#include <dacoexec/detail/integer_coding/domain.hpp>
#include <dacoexec/result.hpp>
#include <limits>

namespace dacoexec::detail::integer_coding::checked {
using number = result<std::uint64_t>;

[[nodiscard]] constexpr auto overflow(std::size_t offset) noexcept -> number
{ return number::fail({ errc::numeric_overflow, field::integer, offset }); }

[[nodiscard]] constexpr auto invalid_parameter() noexcept -> number
{ return number::fail({ errc::invalid_argument, field::limits }); }

// Decode a bounded run terminated by the opposite bit. Arithmetic overflow precedes policy.
[[nodiscard]] constexpr auto
  prefix(bit::input &reader, bool repeated, std::uint64_t maximum, decode_limits limits = {}) noexcept -> number
{
  std::uint64_t count = 0;
  for (;;) {
    auto const offset = reader.bit_offset();
    auto const next = reader.read_bit();
    if (!next.has_value()) { return number::fail(*next.error_if()); }
    if (*next.value_if() != repeated) { return number::success(count); }
    if (count == maximum) { return overflow(offset); }
    if (count == limits.max_unary_bits_) {
      return number::fail({ errc::codeword_limit_exceeded, field::integer, offset });
    }
    ++count;
  }
}

[[nodiscard]] constexpr auto leading_one(bit::input &reader, unsigned width) noexcept -> number
{
  auto const suffix = reader.read_bits(width);
  if (!suffix.has_value()) { return suffix; }
  return number::success((std::uint64_t{ 1 } << width) | *suffix.value_if());
}

[[nodiscard]] constexpr auto read_gamma(bit::input &reader) noexcept -> number
{
  auto const zeros = prefix(reader, false, integer_bits - 1);
  if (!zeros.has_value()) { return zeros; }
  return leading_one(reader, static_cast<unsigned>(*zeros.value_if()));
}

[[nodiscard]] constexpr auto read_delta(bit::input &reader) noexcept -> number
{
  auto const start = reader.bit_offset();
  auto const width = read_gamma(reader);
  if (!width.has_value()) { return width; }
  if (*width.value_if() > integer_bits) { return overflow(start); }
  return leading_one(reader, static_cast<unsigned>(*width.value_if() - 1U));
}

[[nodiscard]] constexpr auto read_rice(bit::input &reader, unsigned shift, decode_limits limits = {}) noexcept -> number
{
  if (shift >= integer_bits) { return invalid_parameter(); }
  auto const quotient = prefix(reader, true, UINT64_MAX >> shift, limits);
  if (!quotient.has_value()) { return quotient; }
  auto const suffix = reader.read_bits(shift);
  if (!suffix.has_value()) { return suffix; }
  return number::success((*quotient.value_if() << shift) | *suffix.value_if());
}

}// namespace dacoexec::detail::integer_coding::checked
#endif
