//! Inverse lookup for standalone FSE log-10 encoding.
#ifndef DACOEXEC_FSE_OUTPUT_TABLE_HPP
#define DACOEXEC_FSE_OUTPUT_TABLE_HPP
#include <array>
#include <cstddef>
#include <dacoexec/detail/fse/counts.hpp>
#include <dacoexec/detail/fse/distribution.hpp>
#include <dacoexec/detail/fse/table.hpp>
#include <dacoexec/detail/model/alphabet.hpp>
#include <dacoexec/result.hpp>

namespace dacoexec::detail::fse {
inline constexpr unsigned encoder_size = 1U << encoder_log;

// For frequency f, spread rows are indexed by ranks f through 2f - 1.
// Encoding finds the unique rank by dropping low state bits. The initial
// rank f is the first row for the lane's last symbol (FSE_initCState2).
class encoder_table
{
public:
  [[nodiscard]] auto build(distribution const &freq) noexcept -> result<void>
  {
    groups_ = {};
    if (freq.log_ != encoder_log) { return result<void>::fail({ errc::invalid_argument, field::normalized_counts }); }
    std::array<std::byte, encoder_size> symbols{};
    auto const placed = spread_into(freq, symbols, 0);
    if (!placed.has_value()) { return placed; }
    unsigned start = 0;
    for (std::size_t symbol = 0; symbol < freq.counts_.size(); ++symbol) {
      auto const count = freq.counts_.at(symbol);
      if (count == 0) { continue; }
      auto const slots = count == -1 ? 1U : static_cast<unsigned>(count);
      groups_.at(symbol) = { .offset_ = start, .slots_ = slots, .bits_ = encoder_log - floor_log(slots) };
      start += slots;
    }
    std::array<unsigned, model::alphabet_size> seen{};
    unsigned row = 0;
    for (auto value : symbols) {
      auto const symbol = std::to_integer<unsigned>(value);
      states_.at(groups_.at(symbol).offset_ + seen.at(symbol)++) = encoder_size + row++;
    }
    return result<void>::success();
  }

  [[nodiscard]] auto encode(unsigned state, std::byte value, bit_writer &out) const -> result<unsigned>
  {
    auto const group = groups_.at(std::to_integer<unsigned>(value));
    using outcome = result<unsigned>;
    if (group.slots_ == 0 || (state != 0 && (state < encoder_size || state >= 2 * encoder_size))) {
      return outcome::fail({ errc::invalid_argument, field::entropy_state });
    }
    if (state == 0) { return outcome::success(states_.at(group.offset_)); }
    auto bits = group.bits_;
    if (state < (group.slots_ << bits)) { --bits; }
    out.put(state, bits);
    return outcome::success(states_.at(group.offset_ + (state >> bits) - group.slots_));
  }

private:
  struct group_info
  {
    unsigned offset_ = 0;
    unsigned slots_ = 0;
    unsigned bits_ = 0;
  };

  std::array<group_info, model::alphabet_size> groups_{};
  std::array<unsigned, encoder_size> states_{};
};

}// namespace dacoexec::detail::fse
#endif
