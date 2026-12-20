//! \file
//! Concatenable integer codes on caller-owned bit streams. See docs/integer.md.
#ifndef DACOEXEC_INTEGER_HPP
#define DACOEXEC_INTEGER_HPP

#include <bit>
#include <cstdint>
#include <dacoexec/bit.hpp>
#include <dacoexec/detail/integer_coding/common.hpp>
#include <dacoexec/detail/integer_coding/exp_golomb.hpp>
#include <dacoexec/detail/integer_coding/leb128.hpp>
#include <dacoexec/detail/integer_coding/sequence.hpp>
#include <dacoexec/detail/integer_coding/universal.hpp>

namespace dacoexec::integer {

template<detail::integer_coding::bit_output Writer>
constexpr auto write_uleb128(Writer &out, std::uint64_t value) -> void
{ detail::integer_coding::write_leb128<false>(out, value); }

[[nodiscard]] constexpr auto read_uleb128(bit_reader &reader) -> std::uint64_t
{ return detail::integer_coding::read_leb128<false>(reader); }

// VarInt always denotes canonical unsigned LEB128.
template<detail::integer_coding::bit_output Writer>
constexpr auto write_varint(Writer &out, std::uint64_t value) -> void
{ write_uleb128(out, value); }

[[nodiscard]] constexpr auto read_varint(bit_reader &reader) -> std::uint64_t { return read_uleb128(reader); }

template<detail::integer_coding::bit_output Writer>
constexpr auto write_sleb128(Writer &out, std::int64_t value) -> void
{ detail::integer_coding::write_leb128<true>(out, std::bit_cast<std::uint64_t>(value)); }

[[nodiscard]] constexpr auto read_sleb128(bit_reader &reader) -> std::int64_t
{ return std::bit_cast<std::int64_t>(detail::integer_coding::read_leb128<true>(reader)); }

template<detail::integer_coding::bit_output Writer>
constexpr auto write_zigzag_uleb128(Writer &out, std::int64_t value) -> void
{
  auto const doubled = std::bit_cast<std::uint64_t>(value) << 1U;
  write_uleb128(out, value < 0 ? ~doubled : doubled);
}

[[nodiscard]] constexpr auto read_zigzag_uleb128(bit_reader &reader) -> std::int64_t
{
  auto const code = read_uleb128(reader);
  auto const magnitude = code >> 1U;
  return std::bit_cast<std::int64_t>((code & 1U) != 0 ? ~magnitude : magnitude);
}

using detail::integer_coding::read_exp_golomb;
using detail::integer_coding::write_exp_golomb;
using detail::integer_coding::read_exp_golomb_sequence;
using detail::integer_coding::write_exp_golomb_sequence;
using detail::integer_coding::read_fibonacci;
using detail::integer_coding::write_fibonacci;
using detail::integer_coding::read_fibonacci_sequence;
using detail::integer_coding::write_fibonacci_sequence;
using detail::integer_coding::read_omega;
using detail::integer_coding::write_omega;
using detail::integer_coding::read_omega_sequence;
using detail::integer_coding::write_omega_sequence;
}// namespace dacoexec::integer
#endif
