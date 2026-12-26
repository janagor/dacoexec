//! \file
//! Order-k Exp-Golomb coding, including gamma(2^64) for order zero.
#ifndef DACOEXEC_INTEGER_CODING_EXP_GOLOMB_HPP
#define DACOEXEC_INTEGER_CODING_EXP_GOLOMB_HPP

#include <cstddef>
#include <cstdint>
#include <dacoexec/bit.hpp>
#include <dacoexec/detail/integer_coding/common.hpp>
#include <dacoexec/detail/integer_coding/gamma.hpp>
#include <dacoexec/detail/integer_coding/sequence.hpp>
#include <dacoexec/error.hpp>
#include <iterator>
#include <utility>

namespace dacoexec::detail::integer_coding {
constexpr auto validate_order(unsigned order) -> void
{
  if (order >= integer_bits) { throw exception(errc::invalid_argument, "Exp-Golomb order exceeds 63"); }
}

template<bit_output Writer> constexpr auto write_exp_golomb(Writer &out, std::uint64_t value, unsigned order) -> void
{
  validate_order(order);
  auto const quotient = value >> order;
  if (quotient == UINT64_MAX) {
    write_value(out, { .value_ = 0, .bit_count_ = integer_bits });
    out.write_bit(true);
    write_value(out, { .value_ = 0, .bit_count_ = integer_bits });
    return;
  }
  write_gamma(out, quotient + 1);
  write_value(out, { .value_ = value, .bit_count_ = order });
}

template<bit_output Writer, unsigned_integer_range R>
constexpr auto write_exp_golomb_sequence(Writer &out, R &&input, unsigned order) -> void
{
  validate_order(order);
  write_sequence(out, std::forward<R>(input), [order](auto &writer, std::uint64_t value) -> void {
    write_exp_golomb(writer, value, order);
  });
}

}// namespace dacoexec::detail::integer_coding
#endif
