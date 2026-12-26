//! Low-bit-first fields shared by DEFLATE and Brotli. Never pull a byte beyond the current field.
#ifndef DACOEXEC_CODEC_LOW_BITS_HPP
#define DACOEXEC_CODEC_LOW_BITS_HPP
#include <cstddef>
#include <cstdint>
#include <dacoexec/detail/codec/count.hpp>
#include <dacoexec/detail/codec/step.hpp>
#include <dacoexec/detail/support/byte.hpp>
#include <dacoexec/result.hpp>
#include <optional>

namespace dacoexec::detail::codec {
// Empty success requests more bytes. A partially fetched field keeps its
// logical start across calls, even if its first byte has already been taken.
using field_result = result<std::optional<unsigned>>;

template<unsigned max_field_bits> class low_bits
{
  static constexpr unsigned capacity = 24;
  static_assert(max_field_bits <= capacity);
  static constexpr unsigned octet = support::bits_per_byte;
  std::uint32_t buffer_ = 0;
  unsigned pending_ = 0;

public:
  constexpr auto read(codec::step_io &pages, unsigned width, field operation) noexcept -> field_result
  {
    auto &position = pages.state_.progress_.bit_offset_;
    if (width > max_field_bits) { return field_result::fail({ errc::invalid_argument, operation, position }); }
    while (pending_ < width) {
      if (pages.input_.empty()) {
        if (!pages.state_.final_) { return field_result::success(std::nullopt); }
        auto const advanced = codec::advance_count(position, pending_, operation);
        if (auto const *error = advanced.error_if()) { return field_result::fail(*error); }
        return field_result::fail({ errc::truncated_input, operation, position });
      }
      auto const byte = std::to_integer<std::uint32_t>(pages.input_.front());
      auto const taken = pages.consume(1, false);
      if (auto const *error = taken.error_if()) { return field_result::fail(*error); }
      buffer_ |= byte << pending_;
      pending_ += octet;
    }
    auto const moved = codec::advance_count(position, width, operation);
    if (auto const *error = moved.error_if()) { return field_result::fail(*error); }
    auto const value = buffer_ & ((1U << width) - 1U);
    buffer_ >>= width;
    pending_ -= width;
    return field_result::success(value);
  }

  // Called only between complete fields. At most seven alignment bits remain.
  [[nodiscard]] constexpr auto alignment() const noexcept -> unsigned { return buffer_; }

  constexpr auto align(codec::step_io &pages) noexcept -> result<void>
  {
    auto const moved = codec::advance_count(pages.state_.progress_.bit_offset_, pending_, field::padding);
    if (moved.has_value()) {
      pending_ = 0;
      buffer_ = 0;
    }
    return moved;
  }
};
}// namespace dacoexec::detail::codec
#endif
