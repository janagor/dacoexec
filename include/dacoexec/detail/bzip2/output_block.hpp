//! Cyclic BWT and checked two-table BZh body serialization.
#ifndef DACOEXEC_DETAIL_BZIP2_OUTPUT_BLOCK_HPP
#define DACOEXEC_DETAIL_BZIP2_OUTPUT_BLOCK_HPP
#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <dacoexec/detail/bwt/transform.hpp>
#include <dacoexec/detail/bzip2/common.hpp>
#include <dacoexec/detail/bzip2/format.hpp>
#include <dacoexec/detail/bzip2/symbols.hpp>
#include <dacoexec/detail/deflate/bits.hpp>
#include <dacoexec/detail/deflate/dynamic.hpp>
#include <dacoexec/result.hpp>
#include <span>

namespace dacoexec::detail::bzip2 {
inline void write_map(auto &output, byte_map const &used)
{
  std::array<unsigned, map_width> groups{};
  std::size_t index = 0;
  for (auto &group : groups) {
    for (unsigned i = 0; i < map_width; ++i) { group = (group << 1U) | static_cast<unsigned>(used.test(index++)); }
    output.write(static_cast<unsigned>(group != 0), 1);
  }
  for (auto group : groups) {
    if (group != 0) { output.write(group, map_width); }
  }
}

inline void write_table(auto &output, std::span<unsigned const> widths)
{
  unsigned previous = widths.front();
  output.write(previous, length_bits);
  for (auto width : widths) {
    while (previous < width) {
      output.write(2, 2);
      ++previous;
    }
    while (previous > width) {
      output.write(3, 2);
      --previous;
    }
    output.write(0, 1);
  }
}

inline auto write_body(auto &output, symbols const &data, unsigned size) -> result<void>
{
  output.write(min_tables, table_bits);
  auto const selectors = ((data.size() - 1) / group_size) + 1;
  output.write(selectors, selector_bits);
  for (std::size_t i = 0; i < selectors; ++i) { output.write(0, 1); }

  // Give even unused symbols a code. The existing length-limited package
  // merge produces complete trees within the bzip2 reader's 20-bit bound.
  lengths counts{};
  for (auto symbol : data) { ++counts.at(symbol); }
  for (auto &count : std::span(counts).first(size)) { count = std::max(count, 1U); }
  lengths widths{};
  auto const built = deflate::package_merge(counts, deflate::max_code_bits, widths);
  if (!built.has_value()) { return built; }
  auto const active = std::span(widths).first(size);
  for (unsigned i = 0; i < min_tables; ++i) { write_table(output, active); }
  canonical codes;
  auto const status = codes.build(active);
  if (!status.has_value()) { return status; }
  auto next = codes.first_;
  std::array<unsigned, max_symbols> words{};
  for (unsigned symbol = 0; symbol < size; ++symbol) { words.at(symbol) = next.at(widths.at(symbol))++; }
  for (auto symbol : data) {
    output.write(words.at(symbol), widths.at(symbol));
    if (!output.status().has_value()) { return output.status(); }
  }
  return output.status();
}

inline auto write_block(auto &output, std::span<std::byte const> encoded, std::uint32_t crc) -> result<void>
{
  // Only complete first-RLE records from a nonempty BZh1 through BZh9 block.
  if (encoded.empty() || encoded.size() > max_level * level_unit) {
    return result<void>::fail({ errc::invalid_argument, field::plain_size });
  }
  auto const block = bwt::transform_block(encoded);
  output.write(block_marker, marker_bits);
  output.write(crc, crc_bits);
  output.write(0, 1);
  output.write(block.primary_index_, primary_bits);
  byte_map used;
  for (auto byte : encoded) { used.set(std::to_integer<unsigned>(byte)); }
  write_map(output, used);
  alphabet const map(used);
  return write_body(output, encode_symbols(block.last_column_, map), map.eob() + 1);
}
}// namespace dacoexec::detail::bzip2
#endif
