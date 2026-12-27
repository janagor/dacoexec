//! Huffman weights and one or four independently terminated reverse streams.
#ifndef DACOEXEC_DETAIL_ZSTD_LITERALS_HPP
#define DACOEXEC_DETAIL_ZSTD_LITERALS_HPP
#include <dacoexec/detail/zstd/reverse_bits.hpp>
#include <dacoexec/detail/zstd/wire.hpp>

namespace dacoexec::detail::zstd {
using weights = std::array<unsigned, alphabet>;

inline auto unpack_weights(bytes input, weights &values, std::uint64_t position) noexcept -> result<unsigned>
{
  using outcome = result<unsigned>;
  fse::distribution frequencies;
  auto const start = position;
  auto const counts = fse::parse_counts(input, frequencies, position);
  if (auto const *error = counts.error_if()) { return outcome::fail(*error); }
  constexpr unsigned max_log = 6;
  if (frequencies.log_ > max_log) { return outcome::fail({ errc::invalid_payload, field::normalized_counts, start }); }
  fse::transitions table;
  auto const built = table.build(frequencies, start);
  if (auto const *error = built.error_if()) { return outcome::fail(*error); }
  reverse_bits bits;
  auto const opened = bits.open(input.subspan(*counts.value_if()), position);
  if (auto const *error = opened.error_if()) { return outcome::fail(*error); }
  std::array states{ bits.pop(frequencies.log_), bits.pop(frequencies.log_) };
  unsigned count = 0;
  while (bits.valid_ && count < alphabet - 1) {
    auto &state = states.at(count % 2);
    auto const entry = table.rows_.at(state);
    values.at(count++) = std::to_integer<unsigned>(entry.symbol_);
    if (entry.bits_ > bits.remaining()) {
      // The state whose update overflows was just emitted. The other
      // lane still has exactly one final symbol.
      if (count >= alphabet - 1) { break; }
      values.at(count) = std::to_integer<unsigned>(table.rows_.at(states.at(count % 2)).symbol_);
      return outcome::success(count + 1);
    }
    state = entry.base_ + bits.pop(entry.bits_);
  }
  return outcome::fail({ errc::invalid_payload, field::literal_tree });
}

struct huffman
{
  struct entry
  {
    std::byte symbol_{};
    std::uint8_t width_{};
  };

  std::array<entry, 1U << max_depth> lookup_{};
  unsigned depth_{};

  auto build(weights &values, unsigned count) noexcept -> status
  {
    unsigned used = 0;
    for (auto weight : std::span(values).first(count)) {
      if (weight > max_depth) { return invalid(field::literal_tree); }
      if (weight != 0) { used += 1U << (weight - 1); }
    }
    depth_ = static_cast<unsigned>(std::bit_width(used));
    if (depth_ == 0 || depth_ > max_depth) { return invalid(field::literal_tree); }
    auto const missing = (1U << depth_) - used;
    if (!std::has_single_bit(missing)) { return invalid(field::literal_tree); }
    values.at(count) = static_cast<unsigned>(std::bit_width(missing));
    auto const leaves = std::ranges::count(values, 1U);
    if (leaves < 2 || leaves % 2 != 0) { return invalid(field::literal_tree); }
    // Unlike DEFLATE, the longest codes precede the shortest ones.
    auto pending = std::span(lookup_).first(1U << depth_);
    for (unsigned weight = 1; weight <= depth_; ++weight) {
      auto const copies = 1U << (weight - 1);
      auto const width = static_cast<std::uint8_t>(depth_ + 1 - weight);
      for (unsigned symbol = 0; symbol <= count; ++symbol) {
        if (values.at(symbol) != weight) { continue; }
        if (copies > pending.size()) { return invalid(field::literal_tree); }
        std::ranges::fill(pending.first(copies), entry{ .symbol_ = static_cast<std::byte>(symbol), .width_ = width });
        pending = pending.subspan(copies);
      }
    }
    return pending.empty() ? status::success() : invalid(field::literal_tree);
  }

  auto read(bytes &input, std::uint64_t base) noexcept -> status
  {
    if (input.empty()) { return invalid(field::literal_tree); }
    constexpr unsigned direct = 128;
    auto const header = first(input);
    input = input.subspan(1);
    weights values{};
    unsigned count{};
    if (header >= direct) {
      count = header - direct + 1;
      auto const size = (count + 1) / 2;
      if (size > input.size()) { return invalid(field::literal_tree); }
      for (unsigned i = 0; i < count; ++i) {
        constexpr unsigned nibble = 15;
        auto const pair = first(input.subspan(i / 2));
        values.at(i) = (i % 2 == 0) ? pair >> 4U : pair & nibble;
      }
      input = input.subspan(size);
    } else {
      if (header > input.size()) { return invalid(field::literal_tree); }
      auto const unpacked = unpack_weights(input.first(header), values, base + octet);
      if (auto const *error = unpacked.error_if()) { return status::fail(*error); }
      count = *unpacked.value_if();
      input = input.subspan(header);
    }
    return build(values, count);
  }

  [[nodiscard]] auto read_symbol(reverse_bits &bits, std::byte &value) const noexcept -> bool
  {
    auto const width = std::min<std::size_t>(bits.remaining(), depth_);
    auto const prefix = fse::read_field(bits.remaining() - width, bits.data_, static_cast<unsigned>(width));
    if (!prefix) { return false; }
    auto const decoded = lookup_.at(*prefix << (depth_ - width));
    if (decoded.width_ > width) { return false; }
    bits.stream_.remaining_ -= decoded.width_;
    value = decoded.symbol_;
    return true;
  }
};

struct literal_section
{
  huffman tree_;
  std::array<reverse_bits, 4> streams_{};
  std::span<std::byte> remaining_;
  bytes raw_;
  std::size_t section_{};
  std::size_t segment_{};
  std::size_t stream_{};
  std::size_t left_{};
  std::size_t count_{};
  std::size_t size_{};
  unsigned kind_{};

  auto split(bytes data, std::uint64_t position) noexcept -> status
  {
    constexpr std::size_t jump_size = 6;
    std::array<std::size_t, 4> lengths{};
    if (count_ == 4) {
      constexpr std::size_t minimum_literals = 6;
      if (size_ < minimum_literals || data.size() < jump_size) { return invalid(field::literal_length); }
      for (auto &length : std::span(lengths).first<3>()) {
        length = support::read_u16_le(data.first<2>());
        data = data.subspan(2);
      }
      position += jump_size * octet;
    }
    for (std::size_t i = 0; i < count_; ++i) {
      auto const length = i + 1 == count_ ? data.size() : lengths.at(i);
      if (length > data.size()) { return invalid(field::literal_length); }
      auto const opened = streams_.at(i).open(data.first(length), position);
      if (!opened.has_value()) { return opened; }
      data = data.subspan(length);
      position += length * octet;
    }
    return status::success();
  }

  // NOLINTBEGIN(cppcoreguidelines-avoid-magic-numbers,readability-magic-numbers) Literal header bit layouts, RFC 8878.
  auto open(bytes body, std::span<std::byte> scratch, std::uint64_t position) noexcept -> status
  {
    if (body.empty()) { return invalid(field::literal_length); }
    auto const tag = first(body);
    kind_ = tag & 3U;
    auto const format = (tag >> 2U) & 3U;
    auto const packed = kind_ >= 2;
    auto const raw_header = format % 2 == 0 ? 1U : (format + 3) / 2;
    auto const header = packed ? std::max(3U, format + 2) : raw_header;
    if (body.size() < header) { return invalid(field::literal_length); }
    auto const fields = little(body.first(header));
    auto const width = ((header * octet) - 4) / 2;
    auto const mask = (1U << width) - 1;
    size_ = static_cast<std::uint32_t>(packed ? ((fields >> 4U) & mask) : (fields >> (header == 1 ? 3U : 4U)));
    if (size_ > scratch.size()) { return invalid(field::literal_length); }
    auto const raw_size = kind_ == 0 ? size_ : 1;
    auto const stored = packed ? static_cast<std::uint32_t>(fields >> (width + 4)) : raw_size;
    if (stored >= body.size() - header) { return invalid(field::payload_size); }
    section_ = header + stored;
    remaining_ = scratch.first(size_);
    raw_ = body.subspan(header, stored);
    if (!packed) { return status::success(); }
    position += std::uint64_t{ header } * octet;
    if (kind_ == 2) {
      auto const loaded = tree_.read(raw_, position);
      if (!loaded.has_value()) { return loaded; }
      position += (stored - raw_.size()) * octet;
    } else if (tree_.depth_ == 0) {
      return invalid(field::literal_tree);
    }
    count_ = format == 0 ? 1 : 4;
    segment_ = (size_ + count_ - 1) / count_;
    stream_ = 0;
    left_ = segment_;
    return split(raw_, position);
  }

  // NOLINTEND(cppcoreguidelines-avoid-magic-numbers,readability-magic-numbers)

  [[nodiscard]] auto done() const noexcept -> bool { return kind_ < 2 ? remaining_.empty() : stream_ == count_; }

  auto advance() noexcept -> status
  {
    constexpr std::size_t batch = 256;
    auto const count = std::min(remaining_.size(), batch);
    if (kind_ < 2) {
      auto const part = remaining_.first(count);
      if (kind_ == 0) {
        std::ranges::copy(raw_.first(count), part.begin());
        raw_ = raw_.subspan(count);
      } else {
        std::ranges::fill(part, raw_.front());
      }
      remaining_ = remaining_.subspan(count);
      return status::success();
    }
    auto &bits = streams_.at(stream_);
    auto const length = std::min(left_, count);
    for (auto &value : remaining_.first(length)) {
      if (!tree_.read_symbol(bits, value)) { return invalid(field::literal_tree); }
    }
    remaining_ = remaining_.subspan(length);
    left_ -= length;
    if (left_ != 0) { return status::success(); }
    ++stream_;
    left_ = std::min(segment_, remaining_.size());
    return bits.finish();
  }
};
}// namespace dacoexec::detail::zstd
#endif
