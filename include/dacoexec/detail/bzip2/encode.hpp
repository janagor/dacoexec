//! Write a single non-randomized bzip2 member with two identical code tables.
#ifndef DACOEXEC_DETAIL_BZIP2_ENCODE_HPP
#define DACOEXEC_DETAIL_BZIP2_ENCODE_HPP

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <dacoexec/detail/bwt/transform.hpp>
#include <dacoexec/detail/bzip2/block.hpp>
#include <dacoexec/detail/bzip2/format.hpp>
#include <dacoexec/detail/bzip2/symbols.hpp>
#include <dacoexec/detail/codec/stream_statistics.hpp>
#include <dacoexec/detail/concepts.hpp>
#include <dacoexec/detail/deflate/bits.hpp>
#include <dacoexec/detail/deflate/dynamic.hpp>
#include <dacoexec/detail/io/output_sink.hpp>
#include <dacoexec/detail/support/byte.hpp>
#include <dacoexec/error.hpp>
#include <functional>
#include <span>

namespace dacoexec::detail::bzip2 {
template<io::byte_output_sink S> class writer
{
public:
  explicit writer(S &sink) : sink_(sink) {}

  void write(std::uint64_t value, unsigned width)
  {
    if (width > marker_bits || value >= (std::uint64_t{ 1 } << width)) {
      throw exception(errc::invalid_argument, "Invalid bzip2 field");
    }
    buffer_ = (buffer_ << width) | value;
    pending_ += width;
    while (pending_ >= support::bits_per_byte) {
      pending_ -= support::bits_per_byte;
      auto const byte = static_cast<std::byte>(buffer_ >> pending_);
      codec::checked_add(size_, 1);
      io::write_bytes(sink_.get(), std::span(&byte, 1));
    }
  }

  [[nodiscard]] auto finish() -> std::uint64_t
  {
    if (pending_ != 0) { write(0, support::bits_per_byte - pending_); }
    return size_;
  }

private:
  std::reference_wrapper<S> sink_;
  std::uint64_t size_ = 0;
  std::uint64_t buffer_ = 0;
  unsigned pending_ = 0;
};

template<class S> void write_map(writer<S> &output, byte_map const &used)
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

template<class S> void write_table(writer<S> &output, std::span<unsigned const> widths)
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

template<class S> void write_body(writer<S> &output, symbols const &data, unsigned size)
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
  if (auto const *error = built.error_if()) { throw exception(error->code_, "Invalid bzip2 code widths"); }
  auto const active = std::span(widths).first(size);
  for (unsigned i = 0; i < min_tables; ++i) { write_table(output, active); }
  canonical codes;
  if (!codes.build(active).has_value()) { throw exception(errc::invalid_payload, "Invalid bzip2 tree"); }
  auto next = codes.first_;
  std::array<unsigned, max_symbols> words{};
  for (unsigned symbol = 0; symbol < size; ++symbol) { words.at(symbol) = next.at(widths.at(symbol))++; }
  for (auto symbol : data) { output.write(words.at(symbol), widths.at(symbol)); }
}

template<byte_input_range R, io::byte_output_sink S>
[[nodiscard]] auto encode(R &source, S &sink, std::size_t level) -> codec::stream_statistics
{
  auto const capacity = block_limit(level);
  writer output(sink);
  for (auto value : { 'B', 'Z', 'h' }) { output.write(static_cast<unsigned>(value), support::bits_per_byte); }
  output.write(level_base + level, support::bits_per_byte);
  codec::stream_statistics stats;
  std::uint32_t combined = 0;
  stats.input_bytes_ =
    split_blocks(source, capacity, [&](std::span<std::byte const> encoded, std::uint32_t crc) -> void {
      auto const block = bwt::transform(encoded);
      output.write(block_marker, marker_bits);
      output.write(crc, crc_bits);
      output.write(0, 1);
      output.write(block.primary_index_, primary_bits);
      byte_map used;
      for (auto byte : encoded) { used.set(std::to_integer<unsigned>(byte)); }
      write_map(output, used);
      alphabet const map(used);
      write_body(output, encode_symbols(block.last_column_, map), map.eob() + 1);
      combined = combine(combined, crc);
      codec::checked_add(stats.frames_, 1);
    });
  output.write(end_marker, marker_bits);
  output.write(combined, crc_bits);
  stats.output_bytes_ = output.finish();
  return stats;
}
}// namespace dacoexec::detail::bzip2
#endif
