//! \file
//! Canonical little-endian base-128 groups, including sign extension.
#ifndef DACOEXEC_INTEGER_CODING_LEB128_HPP
#define DACOEXEC_INTEGER_CODING_LEB128_HPP

#include <cstdint>
#include <dacoexec/detail/integer_coding/common.hpp>
#include <dacoexec/error.hpp>

namespace dacoexec::detail::integer_coding {
template<bool signed_code, bit_output Writer> constexpr auto write_leb128(Writer &out, std::uint64_t value) -> void
{
  auto const extension = signed_code && (value >> last_shift) != 0 ? ones << (integer_bits - group_bits) : 0U;
  for (;;) {
    auto const group = static_cast<std::uint32_t>(value & group_mask);
    value = (value >> group_bits) | extension;
    auto const done = value == (signed_code && (group & group_sign) != 0 ? ones : 0U);
    out.write_bits({ .value_ = done ? group : group | continuation, .bit_count_ = octet_bits });
    if (done) { return; }
  }
}

}// namespace dacoexec::detail::integer_coding
#endif
