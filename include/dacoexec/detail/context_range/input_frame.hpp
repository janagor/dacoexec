//! DCR1 profiles share byte counts and differ only in history selection.
#ifndef DACOEXEC_CONTEXT_RANGE_INPUT_FRAME_HPP
#define DACOEXEC_CONTEXT_RANGE_INPUT_FRAME_HPP
#include <array>
#include <cstddef>
#include <cstdint>
#include <dacoexec/detail/arithmetic/range/code.hpp>
#include <dacoexec/detail/arithmetic/range/input_frame.hpp>
#include <dacoexec/detail/codec/frame_decoder.hpp>
#include <dacoexec/detail/codec/input_frame.hpp>
#include <dacoexec/detail/codec/native_decoder.hpp>
#include <dacoexec/detail/codec/native_fields.hpp>
#include <dacoexec/detail/codec/native_signatures.hpp>
#include <dacoexec/detail/context_range/row.hpp>
#include <dacoexec/detail/context_range/state.hpp>
#include <dacoexec/detail/model/contexts.hpp>
#include <optional>
#include <span>

namespace dacoexec::detail::context_range {
struct byte_model : byte_state
{
  auto decode(arithmetic::range_code &code,
    codec::native_header const &header,
    std::span<std::byte> storage,
    std::uint64_t position) noexcept -> arithmetic::interval_result
  {
    auto &active = current(storage, header.uncompressed_size_);
    auto const slot = code.cumulative(active.total_, { position });
    if (auto const *error = slot.error_if()) { return arithmetic::interval_result::fail(*error); }
    // All weights are positive and slot is strictly smaller than their sum.
    std::uint32_t lower = 0;
    std::size_t index = 0;
    while (lower + active.counts_.at(index) <= *slot.value_if()) { lower += active.counts_.at(index++); }
    auto const chosen = code.select(lower, active.counts_.at(index), active.total_, { position });
    if (auto const *error = chosen.error_if()) { return arithmetic::interval_result::fail(*error); }
    auto const symbol = static_cast<std::uint8_t>(index);
    observe(active, symbol, header.kind_);
    return arithmetic::interval_result::success(symbol);
  }
};

using packed_body = arithmetic::range_body<byte_model>;
using input_decoder =
  codec::frame_decoder<codec::input_frame<packed_body>, signature, codec::native_limits, codec::two_profiles>;
}// namespace dacoexec::detail::context_range
#endif
