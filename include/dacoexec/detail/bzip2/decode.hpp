//! Read concatenated, non-randomized bzip2 members.
#ifndef DACOEXEC_DETAIL_BZIP2_DECODE_HPP
#define DACOEXEC_DETAIL_BZIP2_DECODE_HPP

#include <array>
#include <cstddef>
#include <cstdint>
#include <dacoexec/detail/bwt/transform.hpp>
#include <dacoexec/detail/bzip2/block.hpp>
#include <dacoexec/detail/bzip2/format.hpp>
#include <dacoexec/detail/bzip2/symbols.hpp>
#include <dacoexec/detail/codec/stream_statistics.hpp>
#include <dacoexec/detail/concepts.hpp>
#include <dacoexec/detail/io/output_sink.hpp>
#include <dacoexec/detail/mtf/list.hpp>
#include <dacoexec/detail/support/byte.hpp>
#include <dacoexec/error.hpp>
#include <ranges>
#include <span>
#include <vector>

namespace dacoexec::detail::bzip2 {
template<byte_input_range R> class reader
{
public:
  explicit reader(R &source) : cursor_(std::ranges::begin(source)), end_(std::ranges::end(source)) {}

  // Needed fields fit in 48 bits plus at most seven bits of lookahead.
  template<unsigned width> [[nodiscard]] auto read() -> std::uint64_t
  {
    static_assert(width > 0 && width <= marker_bits);
    while (pending_ < width) {
      if (cursor_ == end_) { throw exception(errc::truncated_input, "Short bzip2 field"); }
      auto const value = support::to_byte(static_cast<std::ranges::range_value_t<R>>(*cursor_));
      ++cursor_;
      codec::checked_add(consumed_, 1);
      buffer_ = (buffer_ << support::bits_per_byte) | std::to_integer<unsigned>(value);
      pending_ += support::bits_per_byte;
    }
    pending_ -= width;
    return (buffer_ >> pending_) & ((std::uint64_t{ 1 } << width) - 1);
  }

  [[nodiscard]] auto bit() -> bool { return read<1>() != 0; }

  [[nodiscard]] auto octet() -> unsigned { return static_cast<unsigned>(read<support::bits_per_byte>()); }

  [[nodiscard]] auto empty() const -> bool { return cursor_ == end_; }

  [[nodiscard]] auto consumed() const noexcept -> std::uint64_t { return consumed_; }

  void align()
  {
    if ((buffer_ & ((std::uint64_t{ 1 } << pending_) - 1)) != 0) {
      throw exception(errc::invalid_payload, "Nonzero bzip2 padding");
    }
    pending_ = 0;
  }

private:
  std::ranges::iterator_t<R> cursor_;
  std::ranges::sentinel_t<R> end_;
  std::uint64_t buffer_ = 0;
  std::uint64_t consumed_ = 0;
  unsigned pending_ = 0;
};

template<class R> [[nodiscard]] auto read_map(reader<R> &input) -> alphabet
{
  std::array<bool, map_width> groups{};
  for (auto &present : groups) { present = input.bit(); }
  byte_map used;
  for (std::size_t group = 0; group < groups.size(); ++group) {
    if (!groups.at(group)) { continue; }
    bool any = false;
    for (unsigned i = 0; i < map_width; ++i) {
      if (input.bit()) {
        used.set((group * map_width) + i);
        any = true;
      }
    }
    if (!any) { throw exception(errc::invalid_payload, "Empty bzip2 byte group"); }
  }
  if (used.none()) { throw exception(errc::invalid_payload, "Empty bzip2 alphabet"); }
  return alphabet(used);
}

template<class R>
[[nodiscard]] auto read_selectors(unsigned tables, reader<R> &input, std::size_t limit) -> std::vector<std::byte>
{
  auto const count = input.template read<selector_bits>();
  // At most one symbol per BWT byte plus EOB.
  if (count == 0 || count > (limit / group_size) + 1) {
    throw exception(errc::invalid_payload, "Invalid bzip2 selector count");
  }
  std::vector<std::byte> selectors(static_cast<std::size_t>(count));
  mtf::list order;
  for (auto &selector : selectors) {
    unsigned rank = 0;
    while (input.bit()) {
      if (++rank >= tables) { throw exception(errc::invalid_payload, "Invalid bzip2 selector rank"); }
    }
    selector = order.decode(static_cast<std::byte>(rank));
  }
  return selectors;
}

class decode_table
{
public:
  explicit decode_table(std::span<unsigned const> widths)
  {
    if (!codes_.build(widths).has_value()) { throw exception(errc::invalid_payload, "Invalid bzip2 tree"); }
    auto cursor = codes_.offset_;
    unsigned symbol = 0;
    for (auto width : widths) { symbols_.at(cursor.at(width)++) = symbol++; }
  }

  template<class R> [[nodiscard]] auto decode(reader<R> &input) const -> unsigned
  {
    unsigned bits = 0;
    for (unsigned width = 1; width <= max_length; ++width) {
      bits = (bits << 1U) | static_cast<unsigned>(input.bit());
      auto const start = codes_.first_.at(width);
      if (bits >= start && bits - start < codes_.count_.at(width)) {
        return symbols_.at(codes_.offset_.at(width) + (bits - start));
      }
    }
    throw exception(errc::invalid_payload, "Invalid bzip2 codeword");
  }

private:
  canonical codes_;
  std::array<unsigned, max_symbols> symbols_{};
};

template<class R> [[nodiscard]] auto read_table(reader<R> &input, unsigned size) -> decode_table
{
  lengths widths{};
  auto active = std::span(widths).first(size);
  auto width = static_cast<unsigned>(input.template read<length_bits>());
  for (auto &length : active) {
    while (true) {
      if (width == 0 || width > max_length) { throw exception(errc::invalid_payload, "Invalid bzip2 code length"); }
      if (!input.bit()) { break; }
      if (input.bit()) {
        --width;
      } else {
        ++width;
      }
    }
    length = width;
  }
  return decode_table(active);
}

// Follow bzip2's forward permutation. If malformed data has a cycle
// whose length does not divide the block size, the backward BWT walk
// can check the CRC against a different sequence of plaintext bytes.
[[nodiscard]] inline auto inverse_block(std::vector<std::byte> const &last, std::uint32_t row) -> std::vector<std::byte>
{
  std::array<std::uint32_t, bwt::alphabet_size> starts{};
  for (auto value : last) { ++starts.at(std::to_integer<unsigned>(value)); }
  bwt::cumulative_starts(starts);
  bwt::indices next(last.size());
  for (std::uint32_t i = 0; i < last.size(); ++i) {
    auto const value = std::to_integer<unsigned>(last.at(i));
    next.at(starts.at(value)++) = i;
  }
  std::vector<std::byte> output(last.size());
  for (auto &value : output) {
    row = next.at(row);
    value = last.at(row);
  }
  return output;
}

template<class R> [[nodiscard]] auto read_block(reader<R> &input, std::size_t limit) -> std::vector<std::byte>
{
  if (input.bit()) { throw exception(errc::unsupported_coder, "Randomized bzip2 blocks are unsupported"); }
  auto const row = static_cast<std::uint32_t>(input.template read<primary_bits>());
  if (row >= limit) { throw exception(errc::invalid_payload, "Excessive bzip2 primary row"); }
  auto const map = read_map(input);
  auto const count = static_cast<unsigned>(input.template read<table_bits>());
  if (count < min_tables || count > max_tables) { throw exception(errc::invalid_payload, "Invalid bzip2 table count"); }
  auto const selectors = read_selectors(count, input, limit);
  std::vector<decode_table> tables;
  tables.reserve(count);
  for (unsigned i = 0; i < count; ++i) { tables.push_back(read_table(input, map.eob() + 1)); }
  std::size_t consumed = 0;
  auto const next = [&]() -> unsigned {
    auto const group = consumed / group_size;
    if (group >= selectors.size()) { throw exception(errc::invalid_payload, "Missing bzip2 selector"); }
    ++consumed;
    return tables.at(std::to_integer<unsigned>(selectors.at(group))).decode(input);
  };
  auto const last = decode_symbols(next, map, limit);
  if (((consumed - 1) / group_size) + 1 != selectors.size() || row >= last.size()) {
    throw exception(errc::invalid_payload, "Unused bzip2 selector or invalid primary row");
  }
  return inverse_block(last, row);
}

template<byte_input_range R, io::byte_output_sink S>
[[nodiscard]] auto decode(R &source, S &sink, std::uint64_t limit) -> codec::stream_statistics
{
  reader input(source);
  codec::stream_statistics totals;
  while (input.consumed() == 0 || !input.empty()) {
    auto const header_error = input.consumed() == 0 ? errc::invalid_archive : errc::invalid_payload;
    if (input.octet() != 'B' || input.octet() != 'Z' || input.octet() != 'h') {
      throw exception(header_error, "Invalid bzip2 signature");
    }
    auto const digit = input.octet();
    if (digit <= level_base || digit > level_base + max_level) { throw exception(header_error, "Invalid bzip2 level"); }
    auto const capacity = block_limit(digit - level_base);
    std::uint32_t combined = 0;
    while (true) {
      auto const marker = input.template read<marker_bits>();
      if (marker == end_marker) { break; }
      if (marker != block_marker) { throw exception(errc::invalid_payload, "Invalid bzip2 marker"); }
      auto const checksum = static_cast<std::uint32_t>(input.template read<crc_bits>());
      auto const block = read_block(input, capacity);
      auto const size = publish(block, checksum, sink, limit - totals.output_bytes_);
      codec::checked_add(totals.output_bytes_, size);
      codec::checked_add(totals.frames_, 1);
      combined = combine(combined, checksum);
    }
    if (input.template read<crc_bits>() != combined) {
      throw exception(errc::checksum_mismatch, "Invalid bzip2 combined CRC");
    }
    input.align();
  }
  totals.input_bytes_ = input.consumed();
  return totals;
}
}// namespace dacoexec::detail::bzip2
#endif
