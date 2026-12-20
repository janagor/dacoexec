//! Bounded raw LZ4 sequences with optional preceding history.
#ifndef DACOEXEC_DETAIL_LZ4_DECODE_HPP
#define DACOEXEC_DETAIL_LZ4_DECODE_HPP
#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <dacoexec/detail/support/endian.hpp>
#include <dacoexec/error.hpp>
#include <limits>
#include <span>
#include <vector>

namespace dacoexec::detail::lz4 {
inline constexpr std::size_t window = std::numeric_limits<std::uint16_t>::max();
inline constexpr std::size_t minimum_match = 4;
inline constexpr std::size_t last_literals = 5;
inline constexpr std::size_t match_margin = 12;
inline constexpr unsigned nibble_bits = 4;
inline constexpr std::size_t saturated = 15;
inline constexpr std::size_t continuation = 255;

using block = std::span<std::byte const>;

[[nodiscard]] inline auto take(block &input) -> std::size_t
{
  if (input.empty()) { throw exception(errc::truncated_input, "Missing LZ4 token or length"); }
  auto const value = std::to_integer<std::size_t>(input.front());
  input = input.subspan(1);
  return value;
}

[[nodiscard]] inline auto length(block &input, std::size_t field, std::size_t remaining) -> std::size_t
{
  if (field > remaining) { throw exception(errc::output_limit_exceeded, "Excess LZ4 output"); }
  if (field == saturated) {
    for (;;) {
      auto const extra = take(input);
      if (extra > remaining - field) { throw exception(errc::output_limit_exceeded, "Excess LZ4 extension"); }
      field += extra;
      if (extra != continuation) { break; }
    }
  }
  return field;
}

[[nodiscard]] inline auto offset(block &input, std::size_t produced, std::size_t history) -> std::size_t
{
  constexpr auto width = sizeof(std::uint16_t);
  if (input.size() < width) { throw exception(errc::truncated_input, "Short LZ4 offset"); }
  auto const distance = support::read_u16_le(input.first<width>());
  input = input.subspan(width);
  if (distance == 0 || (distance > produced && distance - produced > history)) {
    throw exception(errc::invalid_payload, "Invalid LZ4 offset");
  }
  return distance;
}

// Validate and measure first. Only the second pass writes to the exact-sized result.
[[nodiscard]] inline auto parse(block input, block dictionary, std::size_t ceiling, std::span<std::byte> output)
  -> std::size_t
{
  if (!output.empty()) { ceiling = std::min(ceiling, output.size()); }
  std::size_t produced = 0;
  std::size_t last_match = 0;
  for (;;) {
    auto const token = take(input);
    auto const literals = length(input, token >> nibble_bits, ceiling - produced);
    if (literals > input.size()) { throw exception(errc::truncated_input, "Short LZ4 literals"); }
    if (!output.empty()) { std::ranges::copy(input.first(literals), output.subspan(produced).begin()); }
    produced += literals;
    input = input.subspan(literals);
    if (input.empty()) {
      if (last_match != 0 && (literals < last_literals || last_match + literals < match_margin)) {
        throw exception(errc::invalid_payload, "Invalid LZ4 tail");
      }
      return produced;
    }
    auto const distance = offset(input, produced, dictionary.size());
    if (ceiling - produced < minimum_match) { throw exception(errc::output_limit_exceeded, "Excess LZ4 match"); }
    last_match = minimum_match + length(input, token & saturated, ceiling - produced - minimum_match);
    if (!output.empty()) {
      // Read forward so a match can cross from the dictionary into its own output.
      for (auto index = produced; index < produced + last_match; ++index) {
        output.subspan(index).front() = distance > index
                                          ? dictionary.subspan(dictionary.size() - (distance - index)).front()
                                          : output.subspan(index - distance).front();
      }
    }
    produced += last_match;
  }
}

[[nodiscard]] inline auto decode(block input, std::size_t ceiling, block dictionary = {}) -> std::vector<std::byte>
{
  dictionary = dictionary.last(std::min(dictionary.size(), window));
  auto const size = parse(input, dictionary, ceiling, {});
  if (size > std::vector<std::byte>{}.max_size()) { throw exception(errc::numeric_overflow, "LZ4 result too large"); }
  std::vector<std::byte> output(size);
  if (size != 0) { static_cast<void>(parse(input, dictionary, size, output)); }
  return output;
}
}// namespace dacoexec::detail::lz4
#endif
