//! Reverse tANS bit packing. Align the last partial byte in place.
#ifndef DACOEXEC_TANS_WRITER_HPP
#define DACOEXEC_TANS_WRITER_HPP
#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <dacoexec/detail/ans/tans/inverse.hpp>
#include <dacoexec/detail/ans/tans/transitions.hpp>
#include <dacoexec/detail/support/byte.hpp>
#include <dacoexec/detail/support/endian.hpp>
#include <dacoexec/result.hpp>
#include <limits>
#include <ranges>
#include <span>
#include <vector>

namespace dacoexec::detail::ans::tans {
constexpr auto bit_count(std::uint32_t count, unsigned added) noexcept -> result<std::uint32_t>
{
  if (added > std::numeric_limits<std::uint32_t>::max() - count) {
    return result<std::uint32_t>::fail({ errc::numeric_overflow, field::payload_size });
  }
  return result<std::uint32_t>::success(count + added);
}

inline auto
  write(std::span<std::byte const> plain, inverse const &table, std::vector<std::byte> &payload, std::size_t capacity)
    -> result<bool>
{
  using outcome = result<bool>;
  constexpr auto bits = support::bits_per_byte;
  constexpr unsigned mask = (1U << bits) - 1U;
  payload.clear();
  if (capacity <= payload_prefix_size) { return outcome::success(false); }
  payload.resize(payload_prefix_size);
  std::uint32_t count = 0;
  std::uint32_t state = 0;
  std::uint32_t buffer = 0;
  unsigned available = 0;
  for (auto value : std::views::reverse(plain)) {
    auto const step = table.encode(state, std::to_integer<unsigned>(value));
    if (auto const *error = step.error_if()) { return outcome::fail(*error); }
    auto const &next = *step.value_if();
    auto const advanced = bit_count(count, next.num_bits_);
    if (auto const *error = advanced.error_if()) { return outcome::fail(*error); }
    count = *advanced.value_if();
    state = next.state_;
    buffer |= next.bits_ << available;
    available += next.num_bits_;
    while (available >= bits) {
      payload.push_back(static_cast<std::byte>(buffer & mask));
      if (payload.size() == capacity) { return outcome::success(false); }
      buffer >>= bits;
      available -= bits;
    }
  }
  if (available != 0) {
    payload.push_back(static_cast<std::byte>(buffer));
    if (payload.size() == capacity) { return outcome::success(false); }
  }
  auto const destination = std::ranges::copy(support::write_u32_le(state), payload.begin()).out;
  auto const first = std::ranges::copy(support::write_u32_le(count), destination).out;
  std::ranges::reverse(first, payload.end());
  // The following byte is still untouched when aligning the current one.
  if (available != 0) {
    for (auto cursor = first; cursor != payload.end(); ++cursor) {
      auto value = std::to_integer<unsigned>(*cursor) << (bits - available);
      if (cursor + 1 != payload.end()) { value |= std::to_integer<unsigned>(*(cursor + 1)) >> available; }
      *cursor = static_cast<std::byte>(value & mask);
    }
  }
  return outcome::success(true);
}
}// namespace dacoexec::detail::ans::tans
#endif
