//! Common metadata layout and minimum body sizes.
#ifndef DACOEXEC_DETAIL_ARITHMETIC_LAYOUT_HPP
#define DACOEXEC_DETAIL_ARITHMETIC_LAYOUT_HPP
#include <array>
#include <cstddef>
#include <dacoexec/detail/arithmetic/binary/parameters.hpp>
#include <dacoexec/detail/arithmetic/range/parameters.hpp>
#include <dacoexec/detail/codec/native_fields.hpp>
#include <dacoexec/detail/model/entropy_table.hpp>
#include <dacoexec/detail/support/byte.hpp>

namespace dacoexec::detail::arithmetic {
inline constexpr auto binary_bytes = binary_state_bits / support::bits_per_byte;
inline constexpr std::array<std::size_t, 4> minima{ range_flush_bytes, range_flush_bytes, binary_bytes, binary_bytes };
using codec::native_kind;

constexpr auto layout(native_kind kind) noexcept -> model::model_layout
{
  if (kind == native_kind::compressed) { return model::model_layout::sparse; }
  return kind == native_kind::third ? model::model_layout::binary : model::model_layout::none;
}
}// namespace dacoexec::detail::arithmetic
#endif
