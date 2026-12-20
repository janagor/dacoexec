//! Raw Snappy blocks. The length prefix belongs to the block.
#ifndef DACOEXEC_DETAIL_SNAPPY_BLOCK_HPP
#define DACOEXEC_DETAIL_SNAPPY_BLOCK_HPP

#include <algorithm>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <dacoexec/bit.hpp>
#include <dacoexec/detail/integer_coding/leb128.hpp>
#include <dacoexec/detail/support/endian.hpp>
#include <dacoexec/error.hpp>
#include <iterator>
#include <limits>
#include <span>
#include <vector>

namespace dacoexec::detail::snappy {
using block = std::span<std::byte const>;
using buffer = std::vector<std::byte>;
inline constexpr unsigned tag_bits = 2;
inline constexpr unsigned tag_mask = 3;
inline constexpr unsigned short_literal = 60;
inline constexpr unsigned short_offset = 2048;
inline constexpr unsigned short_copy = 11;
inline constexpr unsigned length_bits = 3;
inline constexpr unsigned max_copy = 64;
inline constexpr unsigned min_match = 4;
inline constexpr unsigned max_prefix = 5;
inline constexpr unsigned two_byte_max = 65535;

[[nodiscard]] inline auto field(block &input, unsigned width) -> std::uint32_t
{
  if (input.size() < width) { throw exception(errc::truncated_input, "Short Snappy field"); }
  std::uint32_t value = 0;
  unsigned shift = 0;
  for (auto byte : input.first(width)) {
    value |= std::to_integer<std::uint32_t>(byte) << shift;
    shift += support::bits_per_byte;
  }
  input = input.subspan(width);
  return value;
}

// Like ULEB128, except redundant groups are permitted and the last group has four bits.
[[nodiscard]] inline auto read_size(block &input) -> std::uint32_t
{
  namespace leb = integer_coding;
  std::uint64_t value = 0;
  for (unsigned shift = 0;; shift += leb::group_bits) {
    auto const byte = field(input, 1);
    if (byte > (std::numeric_limits<std::uint32_t>::max() >> shift)) {
      throw exception(errc::invalid_payload, "Invalid Snappy length prefix");
    }
    if (leb::append_group(value, byte, shift)) { return static_cast<std::uint32_t>(value); }
  }
}

struct copy
{
  std::size_t length_;
  std::size_t offset_;
};

[[nodiscard]] inline auto read_copy(block &input, unsigned tag) -> copy
{
  auto const kind = tag & tag_mask;
  auto const code = tag >> tag_bits;
  if (kind == 1) {
    constexpr auto mask = (1U << length_bits) - 1;
    auto const high = (code >> length_bits) << support::bits_per_byte;
    return { .length_ = min_match + (code & mask), .offset_ = high | field(input, 1) };
  }
  return { .length_ = code + 1, .offset_ = field(input, kind == 2 ? 2 : 4) };
}

// Read forward so a copy may refer to bytes it has just generated.
inline auto expand(std::span<std::byte> output, std::size_t produced, copy match) -> void
{
  if (output.empty()) { return; }
  for (auto index = produced; index < produced + match.length_; ++index) {
    output.subspan(index).front() = output.subspan(index - match.offset_).front();
  }
}

// Verify the whole body before allocating, including for large but permitted prefixes.
inline auto parse(block input, std::size_t expected, std::span<std::byte> output) -> void
{
  std::size_t produced = 0;
  while (produced < expected) {
    auto const tag = field(input, 1);
    if ((tag & tag_mask) == 0) {
      auto const code = tag >> tag_bits;
      auto const last = code < short_literal ? code : field(input, code - short_literal + 1);
      if (last >= expected - produced) { throw exception(errc::invalid_payload, "Excess Snappy literal"); }
      auto const size = static_cast<std::size_t>(last) + 1;
      if (size > input.size()) { throw exception(errc::truncated_input, "Short Snappy literal"); }
      if (!output.empty()) { std::ranges::copy(input.first(size), output.subspan(produced).begin()); }
      input = input.subspan(size);
      produced += size;
    } else {
      auto const match = read_copy(input, tag);
      if (match.offset_ == 0 || match.offset_ > produced || match.length_ > expected - produced) {
        throw exception(errc::invalid_payload, "Invalid Snappy copy");
      }
      expand(output, produced, match);
      produced += match.length_;
    }
  }
  if (!input.empty()) { throw exception(errc::invalid_payload, "Trailing Snappy bytes"); }
}

template<std::uint32_t format_limit = std::numeric_limits<std::uint32_t>::max()>
[[nodiscard]] inline auto decode(block input, std::uint64_t limit) -> buffer
{
  auto const expected = read_size(input);
  if (expected > format_limit) { throw exception(errc::invalid_payload, "Oversized Snappy chunk"); }
  if (expected > limit) { throw exception(errc::output_limit_exceeded, "Snappy output exceeds limit"); }
  parse(input, expected, {});
  if (expected > buffer{}.max_size()) { throw exception(errc::numeric_overflow, "Snappy result too large"); }
  buffer output(expected);
  parse(input, expected, output);
  return output;
}

inline auto literal(buffer &output, block bytes) -> void
{
  if (bytes.empty()) { return; }
  auto const last = static_cast<std::uint32_t>(bytes.size() - 1);
  if (last < short_literal) {
    output.push_back(static_cast<std::byte>(last << tag_bits));
  } else {
    auto const width =
      (static_cast<unsigned>(std::bit_width(last)) + support::bits_per_byte - 1) / support::bits_per_byte;
    output.push_back(static_cast<std::byte>((short_literal + width - 1) << tag_bits));
    auto const encoded = support::write_u32_le(last);
    for (auto byte : block(encoded).first(width)) { output.push_back(byte); }
  }
  for (auto byte : bytes) { output.push_back(byte); }
}

inline auto emit_copy(buffer &output, copy match) -> void
{
  while (match.length_ != 0) {
    auto const count = std::min<std::size_t>(match.length_, max_copy);
    if (match.offset_ < short_offset && count >= min_match && count <= short_copy) {
      auto const high = match.offset_ >> support::bits_per_byte;
      output.push_back(
        static_cast<std::byte>((high << (tag_bits + length_bits)) | ((count - min_match) << tag_bits) | 1U));
      output.push_back(static_cast<std::byte>(match.offset_));
    } else {
      bool const wide = match.offset_ > two_byte_max;
      output.push_back(static_cast<std::byte>(((count - 1) << tag_bits) | (wide ? 3U : 2U)));
      auto const offset = support::write_u32_le(static_cast<std::uint32_t>(match.offset_));
      for (auto byte : block(offset).first(wide ? 4 : 2)) { output.push_back(byte); }
    }
    match.length_ -= count;
  }
}

[[nodiscard]] inline auto encode(block input) -> buffer
{
  buffer output;
  constexpr auto max_size = std::numeric_limits<std::uint32_t>::max();
  if (input.size() > max_size) { throw exception(errc::capacity_exceeded, "Snappy length exceeds u32"); }
  // Allow for literal headers between matches and the prefix.
  constexpr auto margin = 32U;
  constexpr auto divisor = 6U;
  auto const extra = (input.size() / divisor) + margin;
  if (input.size() > output.max_size() - extra) { throw exception(errc::numeric_overflow, "Snappy block too large"); }
  output.reserve(input.size() + extra);
  bit_writer writer(std::back_inserter(output));
  integer_coding::write_leb128<false>(writer, input.size());
  if (input.size() <= min_match) {
    literal(output, input);
    return output;
  }
  constexpr std::uint32_t multiplier = 2654435761U;
  constexpr unsigned shift = 16;
  auto const slots = std::bit_ceil(std::min<std::size_t>(input.size(), 1U << shift));
  std::vector<std::uint32_t> latest(slots, max_size);
  std::size_t start = 0;
  std::size_t pos = 0;
  while (input.size() - pos >= min_match) {
    auto const word = support::read_u32_le(input.subspan(pos).first<min_match>());
    auto &entry = latest.at(((word * multiplier) >> shift) & (slots - 1));
    auto const previous = entry;
    entry = static_cast<std::uint32_t>(pos);
    if (previous == max_size) {
      ++pos;
      continue;
    }
    std::size_t length = 0;
    while (
      length < input.size() - pos && input.subspan(pos + length).front() == input.subspan(previous + length).front()) {
      ++length;
    }
    auto const distance = pos - previous;
    constexpr auto far_min = 6U;
    if (length < (distance > two_byte_max ? far_min : min_match)) {
      ++pos;
      continue;
    }
    literal(output, input.subspan(start, pos - start));
    emit_copy(output, { .length_ = length, .offset_ = distance });
    pos += length;
    start = pos;
  }
  literal(output, input.subspan(start));
  return output;
}
}// namespace dacoexec::detail::snappy
#endif
