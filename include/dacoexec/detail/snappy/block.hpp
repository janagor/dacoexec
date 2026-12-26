//! Raw Snappy blocks. The length prefix belongs to the block.
#ifndef DACOEXEC_DETAIL_SNAPPY_BLOCK_HPP
#define DACOEXEC_DETAIL_SNAPPY_BLOCK_HPP

#include <algorithm>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <dacoexec/detail/snappy/format.hpp>
#include <dacoexec/detail/snappy/prefix.hpp>
#include <dacoexec/detail/support/byte.hpp>
#include <dacoexec/detail/support/endian.hpp>
#include <dacoexec/error.hpp>
#include <dacoexec/result.hpp>
#include <limits>
#include <span>
#include <vector>

namespace dacoexec::detail::snappy {
using buffer = std::vector<std::byte>;

inline void write_size(buffer &output, std::uint32_t count)
{
  while (count > group_mask) {
    output.push_back(static_cast<std::byte>((count & group_mask) | (group_mask + 1)));
    count >>= group_width;
  }
  output.push_back(static_cast<std::byte>(count));
}

struct copy
{
  std::size_t length_;
  std::size_t offset_;
};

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

[[nodiscard]] inline auto pack(block input, std::vector<std::byte> &output) -> result<void>
{
  output.clear();
  constexpr auto max_size = std::numeric_limits<std::uint32_t>::max();
  if (input.size() > max_size) { return result<void>::fail({ errc::capacity_exceeded, field::plain_size }); }
  // Allow for literal headers between matches and the prefix.
  constexpr auto margin = 32U;
  constexpr auto divisor = 6U;
  auto const extra = (input.size() / divisor) + margin;
  if (input.size() > output.max_size() - extra) {
    return result<void>::fail({ errc::numeric_overflow, field::payload_size });
  }
  output.reserve(input.size() + extra);
  write_size(output, static_cast<std::uint32_t>(input.size()));
  if (input.size() <= min_match) {
    literal(output, input);
    return result<void>::success();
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
  return result<void>::success();
}

[[nodiscard]] inline auto encode(block input) -> std::vector<std::byte>
{
  std::vector<std::byte> bytes;
  auto const status = pack(input, bytes);
  if (auto const *error = status.error_if()) { throw exception(error->code_); }
  return bytes;
}
}// namespace dacoexec::detail::snappy
#endif
