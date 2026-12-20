//! \file
//! Byte-renormalized rANS engine.
#ifndef DACOEXEC_ANS_RANS_STATE_HPP
#define DACOEXEC_ANS_RANS_STATE_HPP

#include <algorithm>
#include <array>
#include <dacoexec/detail/model/frequency_model.hpp>
#include <dacoexec/detail/support/endian.hpp>
#include <dacoexec/error.hpp>
#include <iterator>
#include <ranges>
#include <span>
#include <utility>
#include <vector>

namespace dacoexec::detail::ans::rans {
inline constexpr std::uint32_t lower_bound = 1U << 23U;
inline constexpr unsigned byte_bits = dacoexec::detail::support::bits_per_byte;
inline constexpr std::uint32_t radix = 1U << byte_bits;
inline constexpr std::uint32_t byte_mask = radix - 1;
inline constexpr std::size_t state_bytes = sizeof(std::uint32_t);

inline constexpr std::size_t interleaved_lanes = 4;

template<std::size_t lanes = 1, std::ranges::bidirectional_range R, std::size_t symbol_count>
[[nodiscard]] auto encode(R &&source, model::frequency_model<symbol_count> const &model) -> std::vector<std::byte>
{
  static_assert(symbol_count <= model::alphabet_size);
  static_assert(lanes == 1 || lanes == interleaved_lanes);
  std::array<std::uint32_t, lanes> states{};
  states.fill(lower_bound);
  std::vector<std::byte> output(lanes * state_bytes);
  auto &&input = std::forward<R>(source);
  auto const first = std::ranges::begin(input);
  auto cursor = std::ranges::next(first, std::ranges::end(input));
  // Start one past the lane of the last symbol, including partial groups.
  std::size_t lane = 0;
  if constexpr (lanes > 1) { lane = static_cast<std::size_t>(std::ranges::distance(input)) % lanes; }
  while (cursor != first) {
    lane = (lane + lanes - 1) % lanes;
    auto &state = states.at(lane);
    --cursor;
    using source_value = std::ranges::range_value_t<R>;
    auto const symbol =
      std::to_integer<std::uint8_t>(dacoexec::detail::support::to_byte(static_cast<source_value>(*cursor)));
    auto const frequency = model.frequencies().at(symbol);
    if (frequency == 0) {
      throw ::dacoexec::exception(::dacoexec::errc::invalid_argument, "ANS symbol absent from model");
    }
    auto const threshold = (std::uint64_t{ lower_bound } >> model.precision_bits()) * radix * frequency;
    while (state >= threshold) {
      output.push_back(static_cast<std::byte>(state & byte_mask));
      state >>= byte_bits;
    }
    state = ((state / frequency) << model.precision_bits()) + (state % frequency) + model.cumulative().at(symbol);
  }
  auto destination = output.begin();
  for (auto state : states) {
    destination = std::ranges::copy(dacoexec::detail::support::write_u32_le(state), destination).out;
  }
  std::ranges::reverse(destination, output.end());
  return output;
}

template<class Symbol = std::uint8_t, std::size_t lanes = 1, std::size_t symbol_count>
[[nodiscard]] auto decode(std::span<std::byte const> payload,
  model::frequency_model<symbol_count> const &model,
  std::size_t count,
  std::size_t limit) -> std::vector<Symbol>
{
  static_assert(symbol_count <= model::alphabet_size);
  if (count > limit) {
    throw ::dacoexec::exception(::dacoexec::errc::output_limit_exceeded, "ANS output exceeds configured limit");
  }
  static_assert(lanes == 1 || lanes == interleaved_lanes);
  if (payload.size() < lanes * state_bytes) {
    throw ::dacoexec::exception(::dacoexec::errc::invalid_payload, "Invalid ANS size");
  }
  std::array<std::uint32_t, lanes> states{};
  std::size_t position = 0;
  for (std::size_t lane = 0; lane < lanes; ++lane) {
    auto const state = dacoexec::detail::support::read_u32_le(payload.subspan(position).first<state_bytes>());
    if (state < lower_bound || state >= std::uint64_t{ lower_bound } * radix
        || (lane >= count && state != lower_bound)) {
      throw ::dacoexec::exception(::dacoexec::errc::invalid_payload, "Invalid ANS initial state");
    }
    states.at(lane) = state;
    position += state_bytes;
  }
  std::vector<std::uint8_t> lookup(model.total());
  for (std::size_t symbol = 0; symbol < symbol_count; ++symbol) {
    std::fill_n(lookup.begin() + model.cumulative().at(symbol),
      model.frequencies().at(symbol),
      static_cast<std::uint8_t>(symbol));
  }
  std::vector<Symbol> output;
  output.reserve(count);
  for (std::size_t index = 0; index < count; ++index) {
    auto &state = states.at(index % lanes);
    auto const slot = state & (model.total() - 1);
    auto const symbol = lookup.at(slot);
    output.push_back(static_cast<Symbol>(symbol));
    state = (model.frequencies().at(symbol) * (state >> model.precision_bits())) + slot - model.cumulative().at(symbol);
    while (state < lower_bound) {
      if (position == payload.size()) {
        throw ::dacoexec::exception(::dacoexec::errc::invalid_payload, "Truncated ANS payload");
      }
      state = (state << byte_bits) | std::to_integer<std::uint32_t>(payload.subspan(position++).front());
    }
  }
  if (position != payload.size()
      || !std::ranges::all_of(states, [](auto state) -> bool { return state == lower_bound; })) {
    throw ::dacoexec::exception(::dacoexec::errc::invalid_payload, "Invalid ANS terminal state or trailing bytes");
  }
  return output;
}
}// namespace dacoexec::detail::ans::rans
#endif// DACOEXEC_ANS_RANS_STATE_HPP
