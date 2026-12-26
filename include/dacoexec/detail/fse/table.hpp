//! RFC 8878 FSE symbol placement for standalone FSE blocks.
#ifndef DACOEXEC_FSE_TABLE_HPP
#define DACOEXEC_FSE_TABLE_HPP

#include <array>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <dacoexec/detail/fse/count_reader.hpp>
#include <dacoexec/detail/model/alphabet.hpp>
#include <dacoexec/result.hpp>
#include <span>

namespace dacoexec::detail::fse {
inline constexpr std::size_t lanes = 2;
inline constexpr std::size_t max_rows = 1U << max_log;

[[nodiscard]] inline auto floor_log(unsigned value) noexcept -> unsigned
{ return static_cast<unsigned>(std::bit_width(value)) - 1; }

[[nodiscard]] inline auto
  spread_into(distribution const &freq, std::span<std::byte> symbols, std::uint64_t start) noexcept -> result<void>
{
  if (!freq.valid()) { return result<void>::fail({ errc::invalid_payload, field::normalized_counts, start }); }
  auto const size = freq.size();
  if (symbols.size() < size) { return result<void>::fail({ errc::capacity_exceeded, field::workspace }); }
  auto limit = size;
  for (std::size_t i = 0; i < freq.counts_.size(); ++i) {
    if (freq.counts_.at(i) == -1) { symbols.subspan(--limit).front() = static_cast<std::byte>(i); }
  }
  // An odd step visits every position once modulo the power-of-two size.
  constexpr unsigned divisor = 8;
  auto const step = (size / 2) + (size / divisor) + 3;
  unsigned position = 0;
  for (std::size_t i = 0; i < freq.counts_.size(); ++i) {
    for (int j = 0; j < freq.counts_.at(i); ++j) {
      symbols.subspan(position).front() = static_cast<std::byte>(i);
      position = (position + step) & (size - 1);
      while (position >= limit) { position = (position + step) & (size - 1); }
    }
  }
  return result<void>::success();
}

struct state_entry
{
  std::uint16_t base_;
  std::uint8_t bits_;
  std::byte symbol_;
  bool initial_;
};

struct transitions
{
  std::array<state_entry, max_rows> rows_{};

  auto build(distribution const &freq, std::uint64_t start) noexcept -> result<void>
  {
    std::array<std::byte, max_rows> symbols{};
    auto const placed = spread_into(freq, symbols, start);
    if (!placed.has_value()) { return placed; }
    std::array<unsigned, model::alphabet_size> seen{};
    auto const size = freq.size();
    for (std::size_t state = 0; state < size; ++state) {
      auto const symbol = symbols.at(state);
      auto const index = std::to_integer<unsigned>(symbol);
      auto const count = freq.counts_.at(index);
      auto const slots = count == -1 ? 1U : static_cast<unsigned>(count);
      auto const rank = slots + seen.at(index)++;
      auto const bits = freq.log_ - floor_log(rank);
      rows_.at(state) = { .base_ = static_cast<std::uint16_t>((rank << bits) - size),
        .bits_ = static_cast<std::uint8_t>(bits),
        .symbol_ = symbol,
        .initial_ = rank == slots };
    }
    return result<void>::success();
  }
};
}// namespace dacoexec::detail::fse
#endif// DACOEXEC_FSE_TABLE_HPP
