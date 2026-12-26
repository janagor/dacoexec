//! Two interleaved standalone FSE states. The frame supplies the decoded length.
#ifndef DACOEXEC_FSE_PAYLOAD_HPP
#define DACOEXEC_FSE_PAYLOAD_HPP

#include <algorithm>
#include <array>
#include <bit>
#include <cstddef>
#include <dacoexec/detail/fse/counts.hpp>
#include <dacoexec/detail/fse/normalize.hpp>
#include <dacoexec/detail/fse/table.hpp>
#include <dacoexec/detail/model/frequency.hpp>
#include <ranges>
#include <span>
#include <vector>

namespace dacoexec::detail::fse {
[[noreturn]] inline void invalid() { throw exception(errc::invalid_payload, "Invalid FSE payload"); }

inline constexpr unsigned encoder_size = 1U << encoder_log;

[[nodiscard]] inline auto spread(distribution const &freq) -> std::vector<std::byte>
{
  std::vector<std::byte> symbols(freq.size());
  if (!spread_into(freq, symbols, 0).has_value()) { invalid(); }
  return symbols;
}

// For frequency f, spread rows are indexed by ranks f through 2f - 1.
// Encoding finds the unique rank by dropping low state bits. The initial
// rank f is the first row for the lane's last symbol (FSE_initCState2).
class encoder_table
{
public:
  explicit encoder_table(distribution const &freq)
  {
    auto const symbols = spread(freq);
    unsigned start = 0;
    for (std::size_t symbol = 0; symbol < freq.counts_.size(); ++symbol) {
      auto const count = freq.counts_.at(symbol);
      if (count == 0) { continue; }
      auto const slots = static_cast<unsigned>(count);
      groups_.at(symbol) = { .offset_ = start, .slots_ = slots, .bits_ = encoder_log - floor_log(slots) };
      start += slots;
    }
    std::array<unsigned, model::alphabet_size> seen{};
    unsigned row = 0;
    for (auto value : symbols) {
      auto const symbol = std::to_integer<unsigned>(value);
      states_.at(groups_.at(symbol).offset_ + seen.at(symbol)++) = encoder_size + row++;
    }
  }

  [[nodiscard]] auto encode(unsigned state, std::byte value, bit_writer &out) const -> unsigned
  {
    auto const group = groups_.at(std::to_integer<unsigned>(value));
    if (state == 0) { return states_.at(group.offset_); }
    auto bits = group.bits_;
    if (state < (group.slots_ << bits)) { --bits; }
    out.put(state, bits);
    return states_.at(group.offset_ + (state >> bits) - group.slots_);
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

// Empty means there is no standalone compressed candidate. The native
// adapter retains the original input as RAW for these frames.
[[nodiscard]] inline auto encode_payload(std::span<std::byte const> input) -> std::vector<std::byte>
{
  distribution freq;
  auto const ready = normalize_block(input, freq);
  if (!ready.has_value()) { invalid(); }
  if (!*ready.value_if()) { return {}; }
  encoder_table const table(freq);
  std::vector<std::byte> result;
  result.reserve(input.size());
  bit_writer writer(result);
  if (!write_counts(writer, freq).has_value()) { invalid(); }
  std::array<unsigned, lanes> states{};
  auto index = input.size();
  for (auto value : std::views::reverse(input)) {
    auto &state = states.at(--index % lanes);
    state = table.encode(state, value, writer);
  }
  for (auto state : std::views::reverse(states)) { writer.put(state, encoder_log); }
  writer.put(1, 1);
  writer.finish();
  return result;
}

}// namespace dacoexec::detail::fse
#endif// DACOEXEC_FSE_PAYLOAD_HPP
