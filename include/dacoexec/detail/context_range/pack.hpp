//! DCR1 uses the same history and count updates in both directions.
#ifndef DACOEXEC_CONTEXT_RANGE_PACK_HPP
#define DACOEXEC_CONTEXT_RANGE_PACK_HPP
#include <cstddef>
#include <cstdint>
#include <dacoexec/detail/codec/native_fields.hpp>
#include <dacoexec/detail/context_range/input_frame.hpp>
#include <dacoexec/result.hpp>
#include <span>

namespace dacoexec::detail::context_range {
struct output_model : byte_model
{
  [[nodiscard]] static constexpr auto output_bytes(std::size_t size, codec::native_kind kind) noexcept -> std::size_t
  { return bytes(size, kind == codec::native_kind::alternate); }

  auto encode(std::uint8_t byte, auto &writer, std::span<std::byte> storage, std::size_t size, codec::native_kind kind)
    -> result<void>
  {
    auto &active = current(storage, size);
    std::uint32_t lower = 0;
    for (std::size_t index = 0; index < byte; ++index) { lower += active.counts_.at(index); }
    auto const status = writer.encode(lower, active.counts_.at(byte), active.total_);
    if (status.has_value()) { observe(active, byte, kind); }
    return status;
  }
};
}// namespace dacoexec::detail::context_range
#endif
