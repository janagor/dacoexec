//! Common metadata layout and minimum body sizes.
#ifndef DACOEXEC_DETAIL_ANS_LAYOUT_HPP
#define DACOEXEC_DETAIL_ANS_LAYOUT_HPP
#include <array>
#include <cstddef>
#include <dacoexec/detail/ans/rans/parameters.hpp>
#include <dacoexec/detail/ans/tans/transitions.hpp>
#include <dacoexec/detail/codec/native_fields.hpp>
#include <dacoexec/detail/model/entropy_table.hpp>

namespace dacoexec::detail::ans {
inline constexpr std::array<std::size_t, 3> minima{ rans::state_bytes,
  tans::payload_prefix_size,
  rans::interleaved_lanes * rans::state_bytes };
using codec::native_kind;

constexpr auto layout(native_kind kind) noexcept -> model::model_layout
{ return kind == native_kind::raw ? model::model_layout::none : model::model_layout::sparse; }
}// namespace dacoexec::detail::ans
#endif
