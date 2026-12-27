//! Spread a validated DAN1 probability table into forward tANS transitions.
#ifndef DACOEXEC_TANS_TRANSITIONS_HPP
#define DACOEXEC_TANS_TRANSITIONS_HPP
#include <array>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <dacoexec/detail/model/entropy_table.hpp>
#include <dacoexec/result.hpp>

namespace dacoexec::detail::ans::tans {
inline constexpr std::size_t payload_prefix_size = 2 * sizeof(std::uint32_t);

inline constexpr unsigned min_table_log = 8;
inline constexpr unsigned max_table_log = 12;
inline constexpr unsigned default_table_log = 10;
inline constexpr unsigned transform_shift = 16;

struct decode_entry
{
  std::uint16_t baseline_;
  std::uint8_t symbol_;
  std::uint8_t num_bits_;
};

static_assert(sizeof(decode_entry) == 4);

struct transitions
{
  static constexpr auto capacity = 1U << max_table_log;

  // Only [0, total) is initialized, once, in state order.
  // NOLINTNEXTLINE(hicpp-use-equals-default,modernize-use-equals-default,cppcoreguidelines-pro-type-member-init,hicpp-member-init)
  transitions() noexcept {}

  std::array<decode_entry, capacity> rows_;

  auto build(model::entropy_table const &table, std::uint64_t position) noexcept -> result<void>
  {
    auto const log = table.precision_;
    if (log < min_table_log || log > max_table_log) {
      return result<void>::fail({ errc::invalid_frame, field::normalized_counts, position });
    }
    auto const size = table.total();
    auto const step = (size >> 1U) + (size >> 3U) + 3U;
    std::uint32_t slot = 0;
    // An odd stride visits every slot once in a power-of-two table.
    for (std::size_t symbol = 0; symbol < model::alphabet_size; ++symbol) {
      for (auto count = table.frequencies_.at(symbol); count != 0; --count) {
        rows_.at(slot).symbol_ = static_cast<std::uint8_t>(symbol);
        slot = (slot + step) & (size - 1U);
      }
    }
    auto next = table.frequencies_;
    for (std::uint32_t state = 0; state < size; ++state) {
      auto &entry = rows_.at(state);
      auto const value = next.at(entry.symbol_)++;
      entry.num_bits_ = static_cast<std::uint8_t>(log + 1U - static_cast<unsigned>(std::bit_width(value)));
      entry.baseline_ = static_cast<std::uint16_t>((value << entry.num_bits_) - size);
    }
    return result<void>::success();
  }
};
}// namespace dacoexec::detail::ans::tans
#endif
