//! \file
//! Canonical little-endian base-128 groups, including sign extension.
#ifndef DACOEXEC_INTEGER_CODING_LEB128_HPP
#define DACOEXEC_INTEGER_CODING_LEB128_HPP

#include <cstdint>
#include <dacoexec/detail/integer_coding/common.hpp>
#include <dacoexec/error.hpp>

namespace dacoexec::detail::integer_coding {
inline constexpr unsigned octet_bits = 8;
inline constexpr unsigned group_bits = 7;
inline constexpr unsigned group_mask = 127;
inline constexpr unsigned continuation = 128;
inline constexpr unsigned group_sign = 64;
inline constexpr unsigned last_shift = 63;
inline constexpr auto ones = UINT64_MAX;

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

// Shared byte step for canonical integer codes and formats with their own
// width limits and padding rules. The caller validates the terminal group.
constexpr auto append_group(std::uint64_t &value, std::uint64_t octet, unsigned shift) -> bool
{
  value |= (octet & group_mask) << shift;
  return (octet & continuation) == 0;
}

template<bool signed_code> constexpr auto read_leb128(bit_reader &reader) -> std::uint64_t
{
  std::uint64_t value = 0;
  bool previous_sign = false;
  for (unsigned shift = 0;; shift += group_bits) {
    auto const octet = reader.read_bits(octet_bits);
    auto const group = octet & group_mask;
    if (shift == last_shift) {
      // Only bit 63 remains. Reject continuation and invalid high bits before shifting.
      if (octet != 0 && octet != (signed_code ? group_mask : 1U)) {
        throw exception(errc::numeric_overflow, "LEB128 exceeds 64 bits");
      }
    }
    if (append_group(value, octet, shift)) {
      if (shift != 0 && group == (signed_code && previous_sign ? group_mask : 0U)) {
        throw exception(errc::invalid_payload, "redundant LEB128 group");
      }
      if (signed_code && shift < last_shift && (group & group_sign) != 0) { value |= ones << (shift + group_bits); }
      return value;
    }
    previous_sign = (group & group_sign) != 0;
  }
}
}// namespace dacoexec::detail::integer_coding
#endif
