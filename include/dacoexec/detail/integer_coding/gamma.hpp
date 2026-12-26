//! \file
//! Elias Gamma coding of positive uint64_t values.

#ifndef DACOEXEC_INTEGER_CODING_GAMMA_HPP
#define DACOEXEC_INTEGER_CODING_GAMMA_HPP

#include <bit>
#include <cstdint>
#include <dacoexec/bit.hpp>
#include <dacoexec/detail/integer_coding/common.hpp>
#include <dacoexec/error.hpp>
#include <stdexcept>

namespace dacoexec::detail::integer_coding {

template<bit_output Writer> constexpr auto write_gamma(Writer &out, std::uint64_t value) -> void
{
  (void)gamma_bit_length(value);
  auto const width = static_cast<unsigned>(std::bit_width(value));
  ::dacoexec::detail::integer_coding::write_value(out, { .value_ = 0U, .bit_count_ = width - 1U });
  ::dacoexec::detail::integer_coding::write_value(out, { .value_ = value, .bit_count_ = width });
}

// Malformed values may consume input before throwing; the reader remains bounded.
}// namespace dacoexec::detail::integer_coding

#endif// DACOEXEC_INTEGER_CODING_GAMMA_HPP
