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
#include <span>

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

struct golomb_parts
{
  std::uint64_t quotient_;
  std::uint64_t remainder_;
};

[[nodiscard]] constexpr auto golomb_value(std::uint32_t divisor, golomb_parts parts, std::size_t start) noexcept
  -> number
{
  if (divisor == 0) { return invalid_parameter(); }
  auto const [quotient, remainder] = parts;
  if (quotient > (UINT64_MAX - remainder) / divisor) { return overflow(start); }
  return number::success((quotient * divisor) + remainder);
}

[[nodiscard]] constexpr auto read_golomb(bit::input &reader, std::uint32_t divisor, decode_limits limits = {}) noexcept
  -> number
{
  if (divisor == 0) { return invalid_parameter(); }
  auto const start = reader.bit_offset();
  auto const quotient = prefix(reader, true, UINT64_MAX / divisor, limits);
  if (!quotient.has_value()) { return quotient; }
  auto const width = static_cast<unsigned>(std::bit_width(divisor - 1U));
  if (width == 0) { return quotient; }
  auto const cutoff = (std::uint64_t{ 1 } << width) - divisor;
  auto const first = reader.read_bits(width - 1U);
  if (!first.has_value()) { return first; }
  auto remainder = *first.value_if();
  if (remainder >= cutoff) {
    auto const last = reader.read_bits(1);
    if (!last.has_value()) { return last; }
    remainder = ((remainder << 1U) | *last.value_if()) - cutoff;
  }
  return golomb_value(divisor, { .quotient_ = *quotient.value_if(), .remainder_ = remainder }, start);
}

[[nodiscard]] constexpr auto read_exp_golomb(bit::input &reader, unsigned order) noexcept -> number
{
  if (order >= integer_bits) { return invalid_parameter(); }
  auto const maximum = integer_bits - order;
  auto const prefix_bits = prefix(reader, false, maximum);
  if (!prefix_bits.has_value()) { return prefix_bits; }
  auto const zeros = static_cast<unsigned>(*prefix_bits.value_if());
  auto const start = reader.bit_offset();
  auto const suffix = reader.read_bits(zeros);
  if (!suffix.has_value()) { return suffix; }
  // At maximum width only a power of two fits. Avoid forming 2^64.
  if (zeros == maximum && *suffix.value_if() != 0) { return overflow(start); }
  auto const quotient =
    zeros == maximum ? UINT64_MAX >> order : ((std::uint64_t{ 1 } << zeros) | *suffix.value_if()) - 1;
  auto const low = reader.read_bits(order);
  if (!low.has_value()) { return low; }
  return number::success((quotient << order) | *low.value_if());
}

[[nodiscard]] constexpr auto read_fibonacci(bit::input &reader) noexcept -> number
{
  std::uint64_t value = 0;
  bool previous = false;
  for (auto weight : weights) {
    auto const digit = reader.read_bit();
    if (!digit.has_value()) { return number::fail(*digit.error_if()); }
    if (*digit.value_if()) {
      if (previous) { return number::success(value); }
      if (weight > UINT64_MAX - value) { return overflow(reader.bit_offset() - 1); }
      value += weight;
    }
    previous = *digit.value_if();
  }
  if (previous) {
    auto const end = reader.read_bit();
    if (!end.has_value()) { return number::fail(*end.error_if()); }
    if (*end.value_if()) { return number::success(value); }
  }
  return overflow(reader.bit_offset() - 1);
}

[[nodiscard]] constexpr auto read_omega(bit::input &reader) noexcept -> number
{
  std::uint64_t width = 1;
  for (;;) {
    auto const more = reader.read_bit();
    if (!more.has_value()) { return number::fail(*more.error_if()); }
    if (!*more.value_if()) { return number::success(width); }
    if (width >= integer_bits) { return overflow(reader.bit_offset() - 1); }
    auto const next = leading_one(reader, static_cast<unsigned>(width));
    if (!next.has_value()) { return next; }
    width = *next.value_if();
  }
}

template<bool signed_code> [[nodiscard]] constexpr auto read_leb128(bit::input &reader) noexcept -> number
{
  std::uint64_t value = 0;
  bool previous_sign = false;
  for (unsigned shift = 0;; shift += group_bits) {
    auto const start = reader.bit_offset();
    auto const next = reader.read_bits(octet_bits);
    if (!next.has_value()) { return next; }
    auto const octet = *next.value_if();
    auto const group = octet & group_mask;
    if (shift == last_shift && octet != 0 && octet != (signed_code ? group_mask : 1U)) { return overflow(start); }
    value |= group << shift;
    if ((octet & continuation) == 0) {
      if (shift != 0 && group == (signed_code && previous_sign ? group_mask : 0U)) {
        return number::fail({ errc::invalid_payload, field::integer, start });
      }
      if (signed_code && shift < last_shift && (group & group_sign) != 0) { value |= ones << (shift + group_bits); }
      return number::success(value);
    }
    previous_sign = (group & group_sign) != 0;
  }
}

template<class Read>
constexpr auto
  read_sequence(bit::input &reader, std::size_t count, std::span<std::uint64_t> output, Read decode) noexcept(
    noexcept(decode(reader))) -> result<void>
{
  if (count > output.size()) { return result<void>::fail({ errc::capacity_exceeded, field::output }); }
  for (auto &item : output.first(count)) {
    auto const decoded = decode(reader);
    if (!decoded.has_value()) { return result<void>::fail(*decoded.error_if()); }
    item = *decoded.value_if();
  }
  return result<void>::success();
}

[[nodiscard]] constexpr auto
  read_gamma_sequence(bit::input &reader, std::size_t count, std::span<std::uint64_t> output) noexcept -> result<void>
{ return read_sequence(reader, count, output, read_gamma); }

[[nodiscard]] constexpr auto
  read_delta_sequence(bit::input &reader, std::size_t count, std::span<std::uint64_t> output) noexcept -> result<void>
{ return read_sequence(reader, count, output, read_delta); }

[[nodiscard]] constexpr auto read_fibonacci_sequence(bit::input &reader,
  std::size_t count,
  std::span<std::uint64_t> output) noexcept -> result<void>
{ return read_sequence(reader, count, output, read_fibonacci); }

[[nodiscard]] constexpr auto
  read_omega_sequence(bit::input &reader, std::size_t count, std::span<std::uint64_t> output) noexcept -> result<void>
{ return read_sequence(reader, count, output, read_omega); }

[[nodiscard]] constexpr auto read_exp_golomb_sequence(bit::input &reader,
  std::size_t count,
  std::span<std::uint64_t> output,
  unsigned order) noexcept -> result<void>
{
  if (order >= integer_bits) { return result<void>::fail({ errc::invalid_argument, field::limits }); }
  return read_sequence(
    reader, count, output, [=](bit::input &cursor) noexcept -> number { return read_exp_golomb(cursor, order); });
}

[[nodiscard]] constexpr auto read_rice_sequence(bit::input &reader,
  std::size_t count,
  std::span<std::uint64_t> output,
  unsigned shift,
  decode_limits limits = {}) noexcept -> result<void>
{
  if (shift >= integer_bits) { return result<void>::fail({ errc::invalid_argument, field::limits }); }
  return read_sequence(
    reader, count, output, [=](bit::input &cursor) noexcept -> number { return read_rice(cursor, shift, limits); });
}

[[nodiscard]] constexpr auto read_golomb_sequence(bit::input &reader,
  std::size_t count,
  std::span<std::uint64_t> output,
  std::uint32_t divisor,
  decode_limits limits = {}) noexcept -> result<void>
{
  if (divisor == 0) { return result<void>::fail({ errc::invalid_argument, field::limits }); }
  return read_sequence(
    reader, count, output, [=](bit::input &cursor) noexcept -> number { return read_golomb(cursor, divisor, limits); });
}

[[nodiscard]] constexpr auto from_positive(std::uint64_t value) noexcept -> number
{
  if (value == 0) { return number::fail({ errc::invalid_argument, field::input }); }
  return number::success(value - 1);
}

}// namespace dacoexec::detail::integer_coding::checked
#endif
