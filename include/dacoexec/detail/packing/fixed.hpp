#ifndef DACOEXEC_PACKING_FIXED_HPP
#define DACOEXEC_PACKING_FIXED_HPP

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <dacoexec/error.hpp>
#include <dacoexec/result.hpp>
#include <limits>
#include <span>
#include <vector>

namespace dacoexec::detail::packing {
inline constexpr std::size_t byte_bits = 8;
inline constexpr std::size_t word_bits = 64;
using words = std::span<std::uint64_t const>;
using bytes = std::span<std::byte const>;

// Callers bound count by the maximum representable word span. Group by eight to
// avoid forming a possibly unrepresentable count of bits.
[[nodiscard]] constexpr auto packed_size(std::size_t count, std::size_t width) noexcept -> std::size_t
{ return (count / byte_bits * width) + (((count % byte_bits * width) + byte_bits - 1) / byte_bits); }

inline auto require_extent(bytes input, std::size_t expected) -> void
{
  if (input.size() < expected) { throw exception(errc::truncated_input); }
  if (input.size() > expected) { throw exception(errc::invalid_payload, "Trailing packed bytes"); }
}

inline auto append_fields(std::vector<std::byte> &output, std::size_t width, words input, std::uint64_t base = 0)
  -> void
{
  std::size_t used = 0;
  for (auto value : input) {
    value -= base;
    if (width < word_bits && (value >> width) != 0) {
      throw exception(errc::invalid_argument, "Value exceeds packed field");
    }
    for (auto remaining = width; remaining != 0;) {
      if (used == 0) { output.emplace_back(); }
      auto const take = std::min(remaining, byte_bits - used);
      output.back() |= static_cast<std::byte>(value << used);
      value >>= take;
      used = (used + take) % byte_bits;
      remaining -= take;
    }
  }
}

inline auto read_fields(bytes input, std::span<std::uint64_t> output, std::size_t width) -> void
{
  std::size_t used = 0;
  for (auto &value : output) {
    value = 0;
    for (std::size_t shift = 0; shift < width;) {
      auto const take = std::min(width - shift, byte_bits - used);
      auto const mask = (1U << take) - 1U;
      value |= ((std::to_integer<std::uint64_t>(input.front()) >> used) & mask) << shift;
      shift += take;
      used = (used + take) % byte_bits;
      if (used == 0) { input = input.subspan(1); }
    }
  }
  if (used != 0 && (input.front() >> used) != std::byte{}) {
    throw exception(errc::invalid_payload, "Nonzero packed padding");
  }
}

inline auto append_word(std::vector<std::byte> &output, std::uint64_t value) -> void
{
  for (std::size_t i = 0; i < sizeof(value); ++i) {
    output.push_back(static_cast<std::byte>(value));
    value >>= byte_bits;
  }
}

[[nodiscard]] inline auto take_word(bytes &input) -> std::uint64_t
{
  std::uint64_t value = 0;
  if (input.size() < sizeof(value)) { throw exception(errc::truncated_input); }
  std::size_t shift = 0;
  for (auto part : input.first(sizeof(value))) {
    value |= std::to_integer<std::uint64_t>(part) << shift;
    shift += byte_bits;
  }
  input = input.subspan(sizeof(value));
  return value;
}

// Checked once before slicing any packed field.
[[nodiscard]] constexpr auto check_input(bytes input,
  std::size_t count,
  std::size_t capacity,
  std::size_t byte_limit,
  std::size_t word_limit) noexcept -> result<void>
{
  if (input.size() > byte_limit) { return result<void>::fail({ errc::capacity_exceeded, field::input }); }
  if (count > word_limit) { return result<void>::fail({ errc::output_limit_exceeded, field::output }); }
  if (count > std::numeric_limits<std::size_t>::max() / sizeof(std::uint64_t)
      || input.size() > std::numeric_limits<std::uint64_t>::max() / byte_bits) {
    return result<void>::fail({ errc::numeric_overflow, field::limits });
  }
  if (capacity < count) { return result<void>::fail({ errc::capacity_exceeded, field::output }); }
  return result<void>::success();
}

[[nodiscard]] constexpr auto bit_index(std::size_t offset) noexcept -> std::uint64_t
{ return static_cast<std::uint64_t>(offset) * byte_bits; }

inline auto read_block(bytes input, std::span<std::uint64_t> output, std::size_t width, std::size_t start = 0) noexcept
  -> result<void>
{
  auto const extent = packed_size(output.size(), width);
  if (input.size() < extent) {
    return result<void>::fail({ errc::truncated_input, field::body, bit_index(start + input.size()) });
  }
  if (input.size() > extent) {
    return result<void>::fail({ errc::invalid_payload, field::end_of_stream, bit_index(start + extent) });
  }
  std::size_t used = 0;
  for (auto &value : output) {
    value = 0;
    for (std::size_t shift = 0; shift < width;) {
      auto const take = std::min(width - shift, byte_bits - used);
      auto const mask = (1U << take) - 1U;
      value |= ((std::to_integer<std::uint64_t>(input.front()) >> used) & mask) << shift;
      shift += take;
      used = (used + take) % byte_bits;
      if (used == 0) { input = input.subspan(1); }
    }
  }
  if (used != 0 && (input.front() >> used) != std::byte{}) {
    return result<void>::fail({ errc::invalid_payload, field::padding, bit_index(start + extent - 1) + used });
  }
  return result<void>::success();
}

[[nodiscard]] inline auto read_word(bytes input) noexcept -> std::uint64_t
{
  std::uint64_t value = 0;

  std::size_t shift = 0;
  for (auto part : input.first(sizeof(value))) {
    value |= std::to_integer<std::uint64_t>(part) << shift;
    shift += byte_bits;
  }

  return value;
}

}// namespace dacoexec::detail::packing
#endif
