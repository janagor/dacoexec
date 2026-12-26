//! One or four rANS states. Finish normalization before selecting the next lane.
#ifndef DACOEXEC_RANS_READER_HPP
#define DACOEXEC_RANS_READER_HPP
#include <array>
#include <cstddef>
#include <cstdint>
#include <dacoexec/detail/ans/rans/parameters.hpp>
#include <dacoexec/detail/model/entropy_table.hpp>
#include <dacoexec/detail/support/endian.hpp>
#include <dacoexec/result.hpp>
#include <span>

namespace dacoexec::detail::ans::rans {
class reader
{
  std::array<std::uint32_t, interleaved_lanes> states_{};
  std::size_t lanes_ = 1;
  std::size_t lane_ = 0;

public:
  // NOLINTNEXTLINE(bugprone-easily-swappable-parameters) Symbol count and absolute wire position.
  auto start(std::span<std::byte const> prefix, std::size_t count, std::uint64_t position) noexcept -> result<void>
  {
    if (prefix.size() != state_bytes && prefix.size() != interleaved_lanes * state_bytes) {
      return result<void>::fail({ errc::invalid_payload, field::entropy_state, position });
    }
    lanes_ = prefix.size() / state_bytes;
    lane_ = 0;
    for (std::size_t lane = 0; lane < lanes_; ++lane) {
      auto const state = support::read_u32_le(prefix.first<state_bytes>());
      if (state < lower_bound || state >= std::uint64_t{ lower_bound } * radix
          || (lane >= count && state != lower_bound)) {
        return result<void>::fail(
          { errc::invalid_payload, field::entropy_state, position + (lane * state_bytes * byte_bits) });
      }
      states_.at(lane) = state;
      prefix = prefix.subspan(state_bytes);
    }
    return result<void>::success();
  }

  [[nodiscard]] auto needs_byte() const noexcept -> bool { return states_.at(lane_) < lower_bound; }

  void feed(std::byte value) noexcept
  {
    auto &state = states_.at(lane_);
    state = (state << byte_bits) | std::to_integer<std::uint32_t>(value);
  }

  [[nodiscard]] auto select(std::size_t index, model::entropy_table const &table) noexcept -> std::byte
  {
    lane_ = index % lanes_;
    auto &state = states_.at(lane_);
    auto const slot = state & (table.total() - 1U);
    auto const symbol = table.symbol_at(slot);
    state = (table.frequencies_.at(symbol) * (state >> table.precision_)) + slot - table.cumulative_.at(symbol);
    return static_cast<std::byte>(symbol);
  }

  [[nodiscard]] auto finish(std::uint64_t start) const noexcept -> result<void>
  {
    for (std::size_t lane = 0; lane < lanes_; ++lane) {
      if (states_.at(lane) != lower_bound) {
        return result<void>::fail(
          { errc::invalid_payload, field::entropy_state, start + (lane * state_bytes * byte_bits) });
      }
    }
    return result<void>::success();
  }
};
}// namespace dacoexec::detail::ans::rans
#endif
