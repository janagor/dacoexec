//! \file
//! Single-pass integer coding sequence operations with caller-owned bit I/O and storage.

#ifndef DACOEXEC_INTEGER_CODING_SEQUENCE_HPP
#define DACOEXEC_INTEGER_CODING_SEQUENCE_HPP

#include <dacoexec/detail/integer_coding/delta.hpp>
#include <dacoexec/detail/integer_coding/golomb.hpp>
#include <dacoexec/detail/integer_coding/rice.hpp>

#include <concepts>
#include <cstddef>
#include <cstdint>
#include <dacoexec/bit.hpp>
#include <dacoexec/detail/integer_coding/common.hpp>
#include <dacoexec/detail/integer_coding/gamma.hpp>
#include <dacoexec/detail/integer_coding/universal.hpp>
#include <functional>
#include <iterator>
#include <limits>
#include <ranges>
#include <type_traits>
#include <utility>

namespace dacoexec::detail::integer_coding {

/** Unsigned integer input, excluding bool, with values representable by uint64_t. */
template<class R>
concept unsigned_integer_range = std::ranges::input_range<R> && std::unsigned_integral<std::ranges::range_value_t<R>>
                                 && (!std::same_as<std::ranges::range_value_t<R>, bool>)
                                 && (std::numeric_limits<std::ranges::range_value_t<R>>::digits <= integer_bits);

/**
 * Consumes input once without copying or buffering the range. Does not finish out.
 * encode(out, value) must write one integer. Source, encoder and sink exceptions
 * propagate; accepted output remains and no rollback is attempted.
 */
template<bit_output Writer, unsigned_integer_range R, class Encode>
  requires std::invocable<Encode &, Writer &, std::uint64_t>
constexpr auto write_sequence(Writer &out, R &&input, Encode encode) -> void
{
  auto &&range = std::forward<R>(input);
  auto cursor = std::ranges::begin(range);
  auto const last = std::ranges::end(range);
  while (cursor != last) {
    using source_value = std::ranges::range_value_t<R>;
    std::invoke(encode, out, static_cast<std::uint64_t>(static_cast<source_value>(*cursor)));
    std::ranges::advance(cursor, 1);
  }
}

/** Writes positive integers using Gamma coding without finalizing out. */
template<bit_output Writer, unsigned_integer_range R>
constexpr auto write_gamma_sequence(Writer &out, R &&input) -> void
{
  write_sequence(
    out, std::forward<R>(input), [](auto &writer, std::uint64_t value) -> void { write_gamma(writer, value); });
}

/** Writes positive integers using Delta coding without finalizing out. */
template<bit_output Writer, unsigned_integer_range R>
constexpr auto write_delta_sequence(Writer &out, R &&input) -> void
{
  write_sequence(
    out, std::forward<R>(input), [](auto &writer, std::uint64_t value) -> void { write_delta(writer, value); });
}

/** Writes positive integers using Fibonacci coding without finalizing out. */
template<bit_output Writer, unsigned_integer_range R>
constexpr auto write_fibonacci_sequence(Writer &out, R &&input) -> void
{
  write_sequence(
    out, std::forward<R>(input), [](auto &writer, std::uint64_t value) -> void { write_fibonacci(writer, value); });
}

/** Writes positive integers using Omega coding without finalizing out. */
template<bit_output Writer, unsigned_integer_range R>
constexpr auto write_omega_sequence(Writer &out, R &&input) -> void
{
  write_sequence(
    out, std::forward<R>(input), [](auto &writer, std::uint64_t value) -> void { write_omega(writer, value); });
}

/** Writes a golomb sequence; parameters are validated even for empty input. */
template<bit_output Writer, unsigned_integer_range R>
constexpr auto write_golomb_sequence(Writer &out, R &&input, std::uint32_t divisor) -> void
{
  ::dacoexec::detail::integer_coding::validate_golomb(divisor);
  write_sequence(out, std::forward<R>(input), [divisor](auto &writer, std::uint64_t value) -> void {
    write_golomb(writer, value, divisor);
  });
}

/** Writes a rice sequence; parameters are validated even for empty input. */
template<bit_output Writer, unsigned_integer_range R>
constexpr auto write_rice_sequence(Writer &out, R &&input, unsigned shift) -> void
{
  ::dacoexec::detail::integer_coding::validate_rice(shift);
  write_sequence(out, std::forward<R>(input), [shift](auto &writer, std::uint64_t value) -> void {
    write_rice(writer, value, shift);
  });
}

}// namespace dacoexec::detail::integer_coding

#endif// DACOEXEC_INTEGER_CODING_SEQUENCE_HPP
