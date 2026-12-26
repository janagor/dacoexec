//! One checked tANS transition. Packed bits are consumed MSB first.
#ifndef DACOEXEC_TANS_READER_HPP
#define DACOEXEC_TANS_READER_HPP
#include <cstddef>
#include <cstdint>
#include <dacoexec/detail/ans/tans/transitions.hpp>
#include <dacoexec/detail/codec/count.hpp>
#include <dacoexec/detail/support/byte.hpp>
#include <dacoexec/detail/support/endian.hpp>
#include <dacoexec/result.hpp>
#include <span>

namespace dacoexec::detail::ans::tans {
inline constexpr std::size_t payload_prefix_size = 2 * sizeof(std::uint32_t);

class reader
{
  std::uint32_t state_ = 0;
  std::uint32_t remaining_ = 0;
  std::uint32_t buffer_ = 0;
  unsigned available_ = 0;

public:
  auto start(std::span<std::byte const, payload_prefix_size> prefix,
    // NOLINTNEXTLINE(bugprone-easily-swappable-parameters) Payload length, state count and absolute position.
    std::size_t bytes,
    std::uint32_t total,
    std::uint64_t start) noexcept -> result<void>
  {
    state_ = support::read_u32_le(prefix.first<sizeof(std::uint32_t)>());
    if (state_ >= total) { return result<void>::fail({ errc::invalid_payload, field::entropy_state, start }); }
    remaining_ = support::read_u32_le(prefix.last<sizeof(std::uint32_t)>());
    constexpr auto bits = support::bits_per_byte;
    if (bytes != (remaining_ / bits) + static_cast<unsigned>(remaining_ % bits != 0)) {
      return result<void>::fail({ errc::invalid_payload, field::payload_size, start + (sizeof(std::uint32_t) * bits) });
    }
    return result<void>::success();
  }

  [[nodiscard]] auto needs_byte(transitions const &table) const noexcept -> bool
  {
    auto const width = table.rows_.at(state_).num_bits_;
    return width <= remaining_ && width > available_;
  }

  void feed(std::byte value) noexcept
  {
    // At most 11 buffered bits before each refill.
    buffer_ = (buffer_ << support::bits_per_byte) | std::to_integer<std::uint32_t>(value);
    available_ += support::bits_per_byte;
  }

  auto select(transitions const &table, std::uint64_t &offset) noexcept -> result<std::byte>
  {
    using outcome = result<std::byte>;
    auto const &entry = table.rows_.at(state_);
    auto const width = entry.num_bits_;
    if (width > remaining_ || width > available_) {
      return outcome::fail({ errc::invalid_payload, field::body, offset });
    }
    auto const advanced = codec::advance_count(offset, width, field::input);
    if (auto const *error = advanced.error_if()) { return outcome::fail(*error); }
    available_ -= width;
    remaining_ -= width;
    state_ = entry.baseline_ + ((buffer_ >> available_) & ((1U << width) - 1U));
    return outcome::success(static_cast<std::byte>(entry.symbol_));
  }

  [[nodiscard]] auto finish(std::uint64_t start, std::uint64_t &offset) const noexcept -> result<void>
  {
    if (remaining_ != 0) { return result<void>::fail({ errc::invalid_payload, field::body, offset }); }
    if (state_ != 0) { return result<void>::fail({ errc::invalid_payload, field::entropy_state, start }); }
    if ((buffer_ & ((1U << available_) - 1U)) != 0) {
      return result<void>::fail({ errc::invalid_payload, field::padding, offset });
    }
    return codec::advance_count(offset, available_, field::input);
  }
};
}// namespace dacoexec::detail::ans::tans
#endif
