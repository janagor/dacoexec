//! \file
//! Concatenable integer codes on caller-owned bit streams. See docs/integer.md.
#ifndef DACOEXEC_INTEGER_HPP
#define DACOEXEC_INTEGER_HPP

#include <bit>
#include <cstdint>
#include <dacoexec/bit.hpp>
#include <dacoexec/detail/integer_coding/read.hpp>
#include <dacoexec/detail/integer_coding/write.hpp>
#include <dacoexec/detail/integer_coding/zigzag.hpp>
#include <dacoexec/result.hpp>

namespace dacoexec::integer {

template<detail::integer_coding::checked::bit_output Writer>
constexpr auto write_uleb128(Writer &out, std::uint64_t value) -> result<void>
{ return detail::integer_coding::checked::write_leb128<false>(out, value); }

[[nodiscard]] constexpr auto read_uleb128(bit_reader &reader) noexcept -> result<std::uint64_t>
{ return detail::integer_coding::checked::read_leb128<false>(reader); }

// VarInt always denotes canonical unsigned LEB128.
template<detail::integer_coding::checked::bit_output Writer>
constexpr auto write_varint(Writer &out, std::uint64_t value) -> result<void>
{ return write_uleb128(out, value); }

[[nodiscard]] constexpr auto read_varint(bit_reader &reader) noexcept -> result<std::uint64_t>
{ return read_uleb128(reader); }

template<detail::integer_coding::checked::bit_output Writer>
constexpr auto write_sleb128(Writer &out, std::int64_t value) -> result<void>
{ return detail::integer_coding::checked::write_leb128<true>(out, std::bit_cast<std::uint64_t>(value)); }

[[nodiscard]] constexpr auto read_sleb128(bit_reader &reader) noexcept -> result<std::int64_t>
{
  auto const raw = detail::integer_coding::checked::read_leb128<true>(reader);
  if (!raw.has_value()) { return result<std::int64_t>::fail(*raw.error_if()); }
  return result<std::int64_t>::success(std::bit_cast<std::int64_t>(*raw.value_if()));
}

template<detail::integer_coding::checked::bit_output Writer>
constexpr auto write_zigzag_uleb128(Writer &out, std::int64_t value) -> result<void>
{ return write_uleb128(out, detail::integer_coding::zigzag_encode(value)); }

[[nodiscard]] constexpr auto read_zigzag_uleb128(bit_reader &reader) noexcept -> result<std::int64_t>
{
  auto const raw = read_uleb128(reader);
  if (!raw.has_value()) { return result<std::int64_t>::fail(*raw.error_if()); }
  return result<std::int64_t>::success(detail::integer_coding::zigzag_decode(*raw.value_if()));
}

using detail::integer_coding::decode_limits;
using detail::integer_coding::checked::read_gamma;
using detail::integer_coding::checked::read_gamma_sequence;
using detail::integer_coding::checked::read_delta;
using detail::integer_coding::checked::read_delta_sequence;
using detail::integer_coding::checked::read_golomb;
using detail::integer_coding::checked::read_golomb_sequence;
using detail::integer_coding::checked::read_rice;
using detail::integer_coding::checked::read_rice_sequence;
using detail::integer_coding::checked::read_fibonacci;
using detail::integer_coding::checked::read_fibonacci_sequence;
using detail::integer_coding::checked::read_omega;
using detail::integer_coding::checked::read_omega_sequence;
using detail::integer_coding::checked::read_exp_golomb;
using detail::integer_coding::checked::read_exp_golomb_sequence;
using detail::integer_coding::checked::from_positive;
using detail::integer_coding::checked::write_gamma;
using detail::integer_coding::checked::write_gamma_sequence;
using detail::integer_coding::checked::write_delta;
using detail::integer_coding::checked::write_delta_sequence;
using detail::integer_coding::checked::write_golomb;
using detail::integer_coding::checked::write_golomb_sequence;
using detail::integer_coding::checked::write_rice;
using detail::integer_coding::checked::write_rice_sequence;
using detail::integer_coding::checked::write_fibonacci;
using detail::integer_coding::checked::write_fibonacci_sequence;
using detail::integer_coding::checked::write_omega;
using detail::integer_coding::checked::write_omega_sequence;
using detail::integer_coding::checked::write_exp_golomb;
using detail::integer_coding::checked::write_exp_golomb_sequence;
using detail::integer_coding::checked::to_positive;
}// namespace dacoexec::integer
#endif
