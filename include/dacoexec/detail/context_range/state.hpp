//! Model state and updates common to both directions.
#ifndef DACOEXEC_DETAIL_CONTEXT_RANGE_STATE_HPP
#define DACOEXEC_DETAIL_CONTEXT_RANGE_STATE_HPP
#include <array>
#include <cstddef>
#include <cstdint>
#include <dacoexec/detail/codec/native_fields.hpp>
#include <dacoexec/detail/context_range/row.hpp>
#include <dacoexec/detail/model/contexts.hpp>
#include <optional>
#include <span>

namespace dacoexec::detail::context_range {
struct byte_state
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
};
}// namespace dacoexec::detail::context_range
#endif
