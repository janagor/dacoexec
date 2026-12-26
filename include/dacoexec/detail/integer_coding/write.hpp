//! Checked integer emission on bit writers with explicit write status.
#ifndef DACOEXEC_INTEGER_CODING_WRITE_HPP
#define DACOEXEC_INTEGER_CODING_WRITE_HPP
#include <array>
#include <bit>
#include <concepts>
#include <cstddef>
#include <cstdint>
#include <dacoexec/detail/bit/output.hpp>
#include <dacoexec/detail/integer_coding/domain.hpp>
#include <dacoexec/result.hpp>
#include <limits>
#include <ranges>
#include <span>
#include <utility>

namespace dacoexec::detail::integer_coding::checked {
template<class Writer>
concept bit_output = requires(Writer &writer) {
  { writer.write_bit(true) } -> std::same_as<result<void>>;
  { writer.write_bits(bit_sequence{}) } -> std::same_as<result<void>>;
};

[[nodiscard]] constexpr auto gamma_bit_length(std::uint64_t value) noexcept -> result<unsigned>
{
  if (value == 0) { return result<unsigned>::fail({ errc::invalid_argument, field::input }); }
  return result<unsigned>::success((2U * static_cast<unsigned>(std::bit_width(value))) - 1U);
}

template<bit_output Writer> constexpr auto write_gamma(Writer &out, std::uint64_t value) -> result<void>
{
  if (value == 0) { return result<void>::fail({ errc::invalid_argument, field::input }); }
  auto const width = static_cast<unsigned>(std::bit_width(value));
  auto const zeros = bit::write_low(out, 0, width - 1U);
  if (!zeros.has_value()) { return zeros; }
  return bit::write_low(out, value, width);
}

[[nodiscard]] constexpr auto delta_bit_length(std::uint64_t value) noexcept -> result<unsigned>
{
  auto const width = static_cast<unsigned>(std::bit_width(value));
  auto const prefix_bits = gamma_bit_length(width);
  if (!prefix_bits.has_value()) { return prefix_bits; }
  return result<unsigned>::success(*prefix_bits.value_if() + width - 1U);
}

template<bit_output Writer> constexpr auto write_delta(Writer &out, std::uint64_t value) -> result<void>
{
  auto const width = static_cast<unsigned>(std::bit_width(value));
  auto const length = write_gamma(out, width);
  if (!length.has_value()) { return length; }
  return bit::write_low(out, value, width - 1U);
}

// NOLINTNEXTLINE(bugprone-easily-swappable-parameters) Quotient and tail bit count.
[[nodiscard]] constexpr auto unary_length(std::uint64_t quotient, unsigned tail) noexcept -> result<std::uint64_t>
{
  auto const suffix = static_cast<std::uint64_t>(tail) + 1;
  if (quotient > UINT64_MAX - suffix) { return result<std::uint64_t>::fail({ errc::numeric_overflow, field::output }); }
  return result<std::uint64_t>::success(quotient + suffix);
}

[[nodiscard]] constexpr auto rice_bit_length(std::uint64_t value, unsigned shift) noexcept -> result<std::uint64_t>
{
  if (shift >= integer_bits) { return result<std::uint64_t>::fail({ errc::invalid_argument, field::limits }); }
  return unary_length(value >> shift, shift);
}

template<bit_output Writer> constexpr auto write_unary(Writer &out, std::uint64_t count) -> result<void>
{
  while (count != 0) {
    auto const width = count > bit::max_codeword_bits ? bit::max_codeword_bits : static_cast<unsigned>(count);
    auto const status = out.write_bits(bit_sequence{ .value_ = bit::low_bit_mask(width), .bit_count_ = width });
    if (!status.has_value()) { return status; }
    count -= width;
  }
  return out.write_bit(false);
}

template<bit_output Writer> constexpr auto write_rice(Writer &out, std::uint64_t value, unsigned shift) -> result<void>
{
  if (shift >= integer_bits) { return result<void>::fail({ errc::invalid_argument, field::limits }); }
  auto const head = write_unary(out, value >> shift);
  if (!head.has_value()) { return head; }
  return bit::write_low(out, value, shift);
}

struct remainder_code
{
  std::uint64_t value_;
  unsigned width_;
};

[[nodiscard]] constexpr auto remainder_bits(std::uint64_t value, std::uint32_t divisor) noexcept -> remainder_code
{
  auto const width = static_cast<unsigned>(std::bit_width(divisor - 1U));
  auto const cutoff = (std::uint64_t{ 1 } << width) - divisor;
  auto const remainder = value % divisor;
  if (remainder < cutoff) { return { .value_ = remainder, .width_ = width - 1U }; }
  return { .value_ = remainder + cutoff, .width_ = width };
}

[[nodiscard]] constexpr auto golomb_bit_length(std::uint64_t value, std::uint32_t divisor) noexcept
  -> result<std::uint64_t>
{
  if (divisor == 0) { return result<std::uint64_t>::fail({ errc::invalid_argument, field::limits }); }
  return unary_length(value / divisor, remainder_bits(value, divisor).width_);
}

template<bit_output Writer>
constexpr auto write_golomb(Writer &out, std::uint64_t value, std::uint32_t divisor) -> result<void>
{
  if (divisor == 0) { return result<void>::fail({ errc::invalid_argument, field::limits }); }
  auto const head = write_unary(out, value / divisor);
  if (!head.has_value()) { return head; }
  auto const [bits, width] = remainder_bits(value, divisor);
  return bit::write_low(out, bits, width);
}

template<bit_output Writer>
constexpr auto write_exp_golomb(Writer &out, std::uint64_t value, unsigned order) -> result<void>
{
  if (order >= integer_bits) { return result<void>::fail({ errc::invalid_argument, field::limits }); }
  auto const quotient = value >> order;
  if (quotient == UINT64_MAX) {
    auto const zeros = bit::write_low(out, 0, integer_bits);
    if (!zeros.has_value()) { return zeros; }
    auto const one = out.write_bit(true);
    if (!one.has_value()) { return one; }
    return bit::write_low(out, 0, integer_bits);
  }
  auto const head = write_gamma(out, quotient + 1U);
  if (!head.has_value()) { return head; }
  return bit::write_low(out, value, order);
}

template<bit_output Writer> constexpr auto write_fibonacci(Writer &out, std::uint64_t value) -> result<void>
{
  if (value == 0) { return result<void>::fail({ errc::invalid_argument, field::input }); }
  std::array<bool, weights.size()> digits{};
  std::size_t width = weights.size();
  while (weights.at(width - 1) > value) { --width; }
  for (auto i = width; i > 0; --i) {
    auto const weight = weights.at(i - 1);
    if (weight <= value) {
      digits.at(i - 1) = true;
      value -= weight;
    }
  }
  for (auto digit : std::span(digits).first(width)) {
    auto const status = out.write_bit(bool{ digit });
    if (!status.has_value()) { return status; }
  }
  return out.write_bit(true);
}

template<bit_output Writer> constexpr auto write_omega(Writer &out, std::uint64_t value) -> result<void>
{
  if (value == 0) { return result<void>::fail({ errc::invalid_argument, field::input }); }
  // The longest chain is UINT64_MAX -> 63 -> 5 -> 2 -> 1.
  std::array<std::uint64_t, 4> chain{};
  std::size_t count = 0;
  while (value > 1) {
    chain.at(count++) = value;
    value = static_cast<std::uint64_t>(std::bit_width(value)) - 1U;
  }
  while (count != 0) {
    auto const part = chain.at(--count);
    auto const written = bit::write_low(out, part, static_cast<unsigned>(std::bit_width(part)));
    if (!written.has_value()) { return written; }
  }
  return out.write_bit(false);
}

template<bool signed_code, bit_output Writer>
constexpr auto write_leb128(Writer &out, std::uint64_t value) -> result<void>
{
  auto const extension = signed_code && (value >> last_shift) != 0 ? ones << (integer_bits - group_bits) : 0U;
  for (;;) {
    auto const group = static_cast<std::uint32_t>(value & group_mask);
    value = (value >> group_bits) | extension;
    auto const done = value == (signed_code && (group & group_sign) != 0 ? ones : 0U);
    auto const status =
      out.write_bits(bit_sequence{ .value_ = done ? group : group | continuation, .bit_count_ = octet_bits });
    if (done || !status.has_value()) { return status; }
  }
}

[[nodiscard]] constexpr auto to_positive(std::uint64_t value) noexcept -> result<std::uint64_t>
{
  if (value == UINT64_MAX) { return result<std::uint64_t>::fail({ errc::numeric_overflow, field::input }); }
  return result<std::uint64_t>::success(value + 1);
}

template<class R>
concept unsigned_integer_range = std::ranges::input_range<R> && std::unsigned_integral<std::ranges::range_value_t<R>>
                                 && (!std::same_as<std::ranges::range_value_t<R>, bool>)
                                 && (std::numeric_limits<std::ranges::range_value_t<R>>::digits <= integer_bits);

template<bit_output Writer, unsigned_integer_range R, class Encode>
// NOLINTNEXTLINE(cppcoreguidelines-missing-std-forward) Borrow temporary ranges while acquiring both endpoints.
constexpr auto write_sequence(Writer &writer, R &&input, Encode encode) -> result<void>
{
  using value = std::ranges::range_value_t<R>;
  auto cursor = std::ranges::begin(input);
  auto const last = std::ranges::end(input);
  for (; cursor != last; ++cursor) {
    auto const word = static_cast<value>(*cursor);
    auto const status = encode(writer, static_cast<std::uint64_t>(word));
    if (!status.has_value()) { return status; }
  }
  return result<void>::success();
}

template<bit_output Writer, unsigned_integer_range R>
[[nodiscard]] constexpr auto write_gamma_sequence(Writer &writer, R &&input) -> result<void>
{ return write_sequence(writer, std::forward<R>(input), write_gamma<Writer>); }

template<bit_output Writer, unsigned_integer_range R>
[[nodiscard]] constexpr auto write_delta_sequence(Writer &writer, R &&input) -> result<void>
{ return write_sequence(writer, std::forward<R>(input), write_delta<Writer>); }

template<bit_output Writer, unsigned_integer_range R>
[[nodiscard]] constexpr auto write_fibonacci_sequence(Writer &writer, R &&input) -> result<void>
{ return write_sequence(writer, std::forward<R>(input), write_fibonacci<Writer>); }

template<bit_output Writer, unsigned_integer_range R>
[[nodiscard]] constexpr auto write_omega_sequence(Writer &writer, R &&input) -> result<void>
{ return write_sequence(writer, std::forward<R>(input), write_omega<Writer>); }

template<bit_output Writer, unsigned_integer_range R>
[[nodiscard]] constexpr auto write_exp_golomb_sequence(Writer &writer, R &&input, unsigned order) -> result<void>
{
  if (order >= integer_bits) { return result<void>::fail({ errc::invalid_argument, field::limits }); }
  return write_sequence(writer, std::forward<R>(input), [=](Writer &out, std::uint64_t value) -> result<void> {
    return write_exp_golomb(out, value, order);
  });
}

template<bit_output Writer, unsigned_integer_range R>
[[nodiscard]] constexpr auto write_rice_sequence(Writer &writer, R &&input, unsigned shift) -> result<void>
{
  if (shift >= integer_bits) { return result<void>::fail({ errc::invalid_argument, field::limits }); }
  return write_sequence(writer, std::forward<R>(input), [=](Writer &out, std::uint64_t value) -> result<void> {
    return write_rice(out, value, shift);
  });
}

template<bit_output Writer, unsigned_integer_range R>
[[nodiscard]] constexpr auto write_golomb_sequence(Writer &writer, R &&input, std::uint32_t divisor) -> result<void>
{
  if (divisor == 0) { return result<void>::fail({ errc::invalid_argument, field::limits }); }
  return write_sequence(writer, std::forward<R>(input), [=](Writer &out, std::uint64_t value) -> result<void> {
    return write_golomb(out, value, divisor);
  });
}

}// namespace dacoexec::detail::integer_coding::checked
#endif
