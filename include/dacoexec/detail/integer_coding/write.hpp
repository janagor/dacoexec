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
#include <span>

namespace dacoexec::detail::integer_coding::checked {
template<class Writer>
concept bit_output = requires(Writer &writer, bit_sequence bits) {
  { writer.write_bit(true) } -> std::same_as<result<void>>;
  { writer.write_bits(bits) } -> std::same_as<result<void>>;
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

}// namespace dacoexec::detail::integer_coding::checked
#endif
