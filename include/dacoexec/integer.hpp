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
#include <dacoexec/detail/integer_coding/read.hpp>
#include <dacoexec/detail/integer_coding/sequence.hpp>
#include <dacoexec/detail/integer_coding/universal.hpp>
#include <dacoexec/result.hpp>

namespace dacoexec::integer {

template<detail::integer_coding::bit_output Writer>
constexpr auto write_uleb128(Writer &out, std::uint64_t value) -> void
{ detail::integer_coding::write_leb128<false>(out, value); }

[[nodiscard]] constexpr auto read_uleb128(bit_reader &reader) noexcept -> result<std::uint64_t>
{ return detail::integer_coding::checked::read_leb128<false>(reader); }

// VarInt always denotes canonical unsigned LEB128.
template<detail::integer_coding::bit_output Writer>
constexpr auto write_varint(Writer &out, std::uint64_t value) -> void
{ write_uleb128(out, value); }

[[nodiscard]] constexpr auto read_varint(bit_reader &reader) noexcept -> result<std::uint64_t>
{ return read_uleb128(reader); }

template<detail::integer_coding::bit_output Writer>
constexpr auto write_sleb128(Writer &out, std::int64_t value) -> void
{ detail::integer_coding::write_leb128<true>(out, std::bit_cast<std::uint64_t>(value)); }

[[nodiscard]] constexpr auto read_sleb128(bit_reader &reader) noexcept -> result<std::int64_t>
{
  auto const raw = detail::integer_coding::checked::read_leb128<true>(reader);
  if (!raw.has_value()) { return result<std::int64_t>::fail(*raw.error_if()); }
  return result<std::int64_t>::success(std::bit_cast<std::int64_t>(*raw.value_if()));
}

template<detail::integer_coding::bit_output Writer>
constexpr auto write_zigzag_uleb128(Writer &out, std::int64_t value) -> void
{
  auto const doubled = std::bit_cast<std::uint64_t>(value) << 1U;
  write_uleb128(out, value < 0 ? ~doubled : doubled);
}

[[nodiscard]] constexpr auto read_zigzag_uleb128(bit_reader &reader) noexcept -> result<std::int64_t>
{
  auto const raw = read_uleb128(reader);
  if (!raw.has_value()) { return result<std::int64_t>::fail(*raw.error_if()); }
  return result<std::int64_t>::success(
    std::bit_cast<std::int64_t>(((*raw.value_if() & 1U) != 0 ? ~(*raw.value_if() >> 1U) : (*raw.value_if() >> 1U))));
}

using detail::integer_coding::write_exp_golomb;
using detail::integer_coding::write_exp_golomb_sequence;
using detail::integer_coding::write_fibonacci;
using detail::integer_coding::write_fibonacci_sequence;
using detail::integer_coding::write_omega;
using detail::integer_coding::write_omega_sequence;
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
}// namespace dacoexec::integer
#endif
