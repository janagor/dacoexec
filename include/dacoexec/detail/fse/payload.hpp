//! Two interleaved standalone FSE states. The frame supplies the decoded length.
#ifndef DACOEXEC_FSE_PAYLOAD_HPP
#define DACOEXEC_FSE_PAYLOAD_HPP

#include <algorithm>
#include <array>
#include <bit>
#include <cstddef>
#include <dacoexec/detail/fse/counts.hpp>
#include <dacoexec/detail/fse/table.hpp>
#include <dacoexec/detail/model/frequency.hpp>
#include <ranges>
#include <span>
#include <vector>

namespace dacoexec::detail::fse {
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
  if (input.size() <= lanes) { return {}; }
  auto const histogram = model::count_frequencies(input);
  if (std::ranges::max(histogram) == input.size()) { return {}; }
  auto const freq = normalize(histogram);
  encoder_table const table(freq);
  std::vector<std::byte> result;
  result.reserve(input.size());
  write_counts(result, freq);
  bit_writer writer(result);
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

struct transition
{
  std::byte symbol_;
  unsigned bits_;
  unsigned base_;
  bool initial_;
};

[[nodiscard]] inline auto decoder_table(distribution const &freq) -> std::vector<transition>
{
  auto const symbols = spread(freq);
  std::array<unsigned, model::alphabet_size> seen{};
  std::vector<transition> table;
  table.reserve(symbols.size());
  auto const size = freq.size();
  for (auto symbol : symbols) {
    auto const index = std::to_integer<unsigned>(symbol);
    auto const count = freq.counts_.at(index);
    auto const slots = count == -1 ? 1U : static_cast<unsigned>(count);
    auto const rank = slots + seen.at(index)++;
    auto const bits = freq.log_ - floor_log(rank);
    table.push_back({ .symbol_ = symbol, .bits_ = bits, .base_ = (rank << bits) - size, .initial_ = rank == slots });
  }
  return table;
}

[[nodiscard]] inline auto decode_payload(std::span<std::byte const> input, std::size_t size) -> std::vector<std::byte>
{
  if (size <= lanes) { invalid(); }
  auto const freq = read_counts(input);
  if (input.empty() || input.back() == std::byte{}) { invalid(); }
  // The highest set bit terminates the stream. Frame size is bounded to 16 MiB.
  auto remaining = ((input.size() - 1) * octet) + floor_log(std::to_integer<unsigned>(input.back()));
  auto const pop = [&](unsigned width) -> unsigned {
    if (width > remaining) { invalid(); }
    remaining -= width;
    auto const value = read_field(remaining, input, width);
    if (!value) { invalid(); }
    return *value;
  };
  std::array<unsigned, lanes> states{};
  for (auto &state : states) { state = pop(freq.log_); }
  auto const table = decoder_table(freq);
  std::vector<std::byte> result;
  result.reserve(size);
  for (std::size_t index = 0; index < size; ++index) {
    auto &state = states.at(index % lanes);
    auto const row = table.at(state);
    result.push_back(row.symbol_);
    if (size - index <= lanes) {
      if (!row.initial_) { invalid(); }
    } else {
      state = row.base_ + pop(row.bits_);
    }
  }
  if (remaining != 0) { invalid(); }
  return result;
}
}// namespace dacoexec::detail::fse
#endif// DACOEXEC_FSE_PAYLOAD_HPP
