//! Reverse rANS encoding with one or four interleaved lanes.
#ifndef DACOEXEC_RANS_WRITER_HPP
#define DACOEXEC_RANS_WRITER_HPP
#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <dacoexec/detail/ans/rans/parameters.hpp>
#include <dacoexec/detail/model/entropy_table.hpp>
#include <dacoexec/detail/support/endian.hpp>
#include <dacoexec/result.hpp>
#include <span>
#include <vector>

namespace dacoexec::detail::ans::rans {
// False means the candidate reached the RAW cost. Never publish partial payloads.
template<std::size_t lanes>
auto write(std::span<std::byte const> plain,
  model::entropy_table const &table,
  std::vector<std::byte> &payload,
  std::size_t capacity) -> result<bool>
{
  static_assert(lanes == 1 || lanes == interleaved_lanes);
  using outcome = result<bool>;
  constexpr auto prefix = lanes * state_bytes;
  payload.clear();
  if (capacity <= prefix) { return outcome::success(false); }
  payload.resize(prefix);
  std::array<std::uint32_t, lanes> states{};
  states.fill(lower_bound);
  for (auto i = plain.size(); i != 0;) {
    --i;
    auto &state = states.at(i % lanes);
    auto const symbol = std::to_integer<std::uint8_t>(plain.subspan(i).front());
    auto const frequency = table.frequencies_.at(symbol);
    if (frequency == 0) { return outcome::fail({ errc::invalid_argument, field::normalized_counts }); }
    auto const threshold = (std::uint64_t{ lower_bound } >> table.precision_) * radix * frequency;
    while (state >= threshold) {
      payload.push_back(static_cast<std::byte>(state & byte_mask));
      if (payload.size() == capacity) { return outcome::success(false); }
      state >>= byte_bits;
    }
    state = ((state / frequency) << table.precision_) + (state % frequency) + table.cumulative_.at(symbol);
  }
  auto destination = payload.begin();
  for (auto state : states) { destination = std::ranges::copy(support::write_u32_le(state), destination).out; }
  std::ranges::reverse(destination, payload.end());
  return outcome::success(true);
}
}// namespace dacoexec::detail::ans::rans
#endif
