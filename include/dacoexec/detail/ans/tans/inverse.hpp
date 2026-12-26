//! Compact inverse for tANS. One slot per decoder state.
#ifndef DACOEXEC_TANS_INVERSE_HPP
#define DACOEXEC_TANS_INVERSE_HPP
#include <array>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <dacoexec/detail/ans/tans/transitions.hpp>
#include <dacoexec/detail/model/entropy_table.hpp>
#include <dacoexec/result.hpp>

namespace dacoexec::detail::ans::tans {
struct transition
{
  std::uint32_t state_;
  unsigned num_bits_;
  std::uint32_t bits_;
};

// Build initializes every symbol and the live prefix of states.
// NOLINTNEXTLINE(cppcoreguidelines-pro-type-member-init,hicpp-member-init)
class inverse
{
  struct transform
  {
    std::uint32_t bias_;
    std::int32_t shift_;
  };

  std::array<transform, model::alphabet_size> symbols_;
  std::array<std::uint16_t, transitions::capacity> states_;
  std::uint32_t size_ = 0;

public:
  auto build(model::entropy_table const &table) noexcept -> result<void>
  {
    size_ = 0;
    transitions forward;
    if (!forward.build(table, 0).has_value()) {
      return result<void>::fail({ errc::invalid_argument, field::normalized_counts });
    }
    auto next = table.cumulative_;
    size_ = table.total();
    for (std::uint32_t state = 0; state < size_; ++state) {
      auto const symbol = forward.rows_.at(state).symbol_;
      states_.at(next.at(symbol)++) = static_cast<std::uint16_t>(state);
    }
    for (std::size_t symbol = 0; symbol < symbols_.size(); ++symbol) {
      auto const frequency = table.frequencies_.at(symbol);
      auto &entry = symbols_.at(symbol);
      if (frequency == 0) {
        entry = {};
        continue;
      }
      // For a state shifted into [M,2M), a single bias selects either
      // width or width-1 bits at the threshold frequency * 2^width.
      auto const width = table.precision_ + 1U - static_cast<unsigned>(std::bit_width(frequency - 1U));
      entry = { .bias_ = (width << transform_shift) - (frequency << width),
        .shift_ = static_cast<std::int32_t>(table.cumulative_.at(symbol)) - static_cast<std::int32_t>(frequency) };
    }
    return result<void>::success();
  }

  // NOLINTNEXTLINE(bugprone-easily-swappable-parameters) The transition maps a state and a byte to another state.
  [[nodiscard]] auto encode(std::uint32_t state, unsigned symbol) const noexcept -> result<transition>
  {
    using outcome = result<transition>;
    if (state >= size_) { return outcome::fail({ errc::invalid_argument, field::entropy_state }); }
    if (symbol >= symbols_.size() || symbols_.at(symbol).bias_ == 0) {
      return outcome::fail({ errc::invalid_argument, field::normalized_counts });
    }
    auto const &entry = symbols_.at(symbol);
    auto const value = state + size_;
    auto const width = (value + entry.bias_) >> transform_shift;
    auto const index = static_cast<std::int32_t>(value >> width) + entry.shift_;
    return outcome::success({ .state_ = states_.at(static_cast<std::size_t>(index)),
      .num_bits_ = width,
      .bits_ = state & ((1U << width) - 1U) });
  }
};
}// namespace dacoexec::detail::ans::tans
#endif
