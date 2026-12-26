//! Low-bit-first DEFLATE fields. Never pull a byte beyond the current field.
#ifndef DACOEXEC_DEFLATE_INPUT_BITS_HPP
#define DACOEXEC_DEFLATE_INPUT_BITS_HPP
#include <dacoexec/detail/codec/low_bits.hpp>
#include <dacoexec/detail/support/byte.hpp>

namespace dacoexec::detail::deflate {
inline constexpr unsigned octet = support::bits_per_byte;
inline constexpr unsigned max_field_bits = 16;// LEN and NLEN
inline constexpr unsigned max_code_bits = 15;

using field_result = codec::field_result;
using input_bits = codec::low_bits<max_field_bits>;
}// namespace dacoexec::detail::deflate
#endif
