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
#include <dacoexec/detail/context_range/row.hpp>
#include <dacoexec/detail/model/contexts.hpp>
#include <optional>
#include <span>

namespace dacoexec::detail::context_range {
struct byte_model
{
  model::contexts<row> table_{};
  std::optional<std::uint8_t> older_;
  std::optional<std::uint8_t> recent_;

  [[nodiscard]] static constexpr auto bytes(std::size_t size, bool order_two = true) noexcept -> std::size_t
  { return model::contexts<row>::bytes(size, order_two); }

  auto current(std::span<std::byte> storage, std::size_t size) noexcept -> row &
  {
    if (!recent_) { return table_.root_; }
    if (!older_) { return table_.single(storage, *recent_); }
    return table_.pair(size, storage, *older_, *recent_);
  }

  void observe(row &active, std::uint8_t byte, codec::native_kind kind) noexcept
  {
    active.observe(byte);
    if (kind == codec::native_kind::alternate) { older_ = recent_; }
    recent_ = byte;
  }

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
inline constexpr auto signature = codec::native_magic<std::array{ 'D', 'C', 'R', '1' }>;
using input_decoder =
  codec::frame_decoder<codec::input_frame<packed_body>, signature, codec::native_limits, codec::two_profiles>;
}// namespace dacoexec::detail::context_range
#endif
