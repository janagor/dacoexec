//! Greedy independent LZ4 blocks with one candidate per hash slot.
#ifndef DACOEXEC_DETAIL_LZ4_ENCODE_HPP
#define DACOEXEC_DETAIL_LZ4_ENCODE_HPP
#include <algorithm>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <dacoexec/detail/lz4/format.hpp>
#include <dacoexec/detail/support/endian.hpp>
#include <dacoexec/error.hpp>
#include <dacoexec/result.hpp>
#include <vector>

namespace dacoexec::detail::lz4 {
inline auto extend(std::vector<std::byte> &output, std::size_t count) -> void
{
  if (count < saturated) { return; }
  count -= saturated;
  while (count >= continuation) {
    output.push_back(static_cast<std::byte>(continuation));
    count -= continuation;
  }
  output.push_back(static_cast<std::byte>(count));
}

inline auto sequence(std::vector<std::byte> &output, block literals, std::size_t distance = 0, std::size_t match = 0)
  -> void
{
  auto const field = distance == 0 ? 0 : match - minimum_match;
  output.push_back(
    static_cast<std::byte>((std::min(literals.size(), saturated) << nibble_bits) | std::min(field, saturated)));
  extend(output, literals.size());
  for (auto value : literals) { output.push_back(value); }
  if (distance == 0) { return; }
  for (auto value : support::write_u16_le(static_cast<std::uint16_t>(distance))) { output.push_back(value); }
  extend(output, field);
}

[[nodiscard]] inline auto slot(block input, std::size_t mask) -> std::size_t
{
  constexpr std::uint32_t multiplier = 2654435761U;
  constexpr unsigned shift = 16;
  auto const key = support::read_u32_le(input.first<minimum_match>());
  return ((key * multiplier) >> shift) & mask;
}

[[nodiscard]] inline auto pack(block input, std::vector<std::byte> &output) -> result<void>
{
  output.clear();
  // Each match saves at least one byte, enough for a split literal extension.
  auto const overhead = (input.size() / continuation) + 2;
  if (input.size() > output.max_size() - overhead) {
    return result<void>::fail({ errc::numeric_overflow, field::payload_size });
  }
  output.reserve(input.size() + overhead);
  std::size_t start = 0;
  if (input.size() > match_margin) {
    auto const slots = std::bit_ceil(std::min(window + 1, input.size()));
    std::vector<std::size_t> latest(slots, input.size());
    std::size_t position = 0;
    while (input.size() - position >= match_margin) {
      auto &entry = latest.at(slot(input.subspan(position), slots - 1));
      auto const candidate = entry;
      entry = position;
      if (candidate == input.size() || position - candidate > window) {
        ++position;
        continue;
      }
      auto const limit = input.size() - position - last_literals;
      std::size_t count = 0;
      while (count < limit && input.subspan(position + count).front() == input.subspan(candidate + count).front()) {
        ++count;
      }
      if (count < minimum_match) {
        ++position;
        continue;
      }
      sequence(output, input.subspan(start, position - start), position - candidate, count);
      position += count;
      start = position;
    }
  }
  sequence(output, input.subspan(start));
  return result<void>::success();
}

[[nodiscard]] inline auto encode(block input) -> std::vector<std::byte>
{
  std::vector<std::byte> bytes;
  auto const status = pack(input, bytes);
  if (auto const *error = status.error_if()) { throw exception(error->code_); }
  return bytes;
}
}// namespace dacoexec::detail::lz4
#endif
