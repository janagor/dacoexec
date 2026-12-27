//! Greedy sequences, predefined FSE tables and direct Huffman weights.
#ifndef DACOEXEC_DETAIL_ZSTD_PACK_HPP
#define DACOEXEC_DETAIL_ZSTD_PACK_HPP
#include <dacoexec/detail/fse/counts.hpp>
#include <dacoexec/detail/fse/table.hpp>
#include <dacoexec/detail/lz77/matcher.hpp>
#include <dacoexec/detail/zstd/wire.hpp>
#include <ranges>
#include <vector>

namespace dacoexec::detail::zstd {
using buffer = std::vector<std::byte>;

template<unsigned count> inline void append(buffer &output, std::uint64_t value)
{
  for (unsigned i = 0; i < count; ++i) {
    output.push_back(static_cast<std::byte>(value));
    value >>= octet;
  }
}

// NOLINTBEGIN(cppcoreguidelines-avoid-magic-numbers,readability-magic-numbers) Literal section bit layouts.
inline void raw_literals(buffer &output, bytes data, bool repeat)
{
  auto const size = data.size();
  auto const kind = static_cast<unsigned>(repeat);
  if (size < 32) {
    append<1>(output, (size << 3U) | kind);
  } else if (size < 4096) {
    append<2>(output, (size << 4U) | 4U | kind);
  } else {
    append<3>(output, (size << 4U) | 12U | kind);
  }
  auto const body = data.first(repeat ? 1 : size);
  output.insert(output.end(), body.begin(), body.end());
}

// Equal-length codes for a small alphabet. Pad missing leaves locally,
// omit the last active weight and let the reader infer it.
inline void pack_literals(buffer &output, bytes data)
{
  if (data.empty() || std::ranges::all_of(data, [&](std::byte value) -> bool { return value == data.front(); })) {
    raw_literals(output, data, !data.empty());
    return;
  }
  constexpr unsigned direct = 128;
  if (std::ranges::any_of(data, [](std::byte value) -> bool { return std::to_integer<unsigned>(value) >= direct; })) {
    raw_literals(output, data, false);
    return;
  }
  std::array<bool, direct> used{};
  for (auto value : data) {
    auto const symbol = std::to_integer<unsigned>(value);
    used.at(symbol) = true;
  }
  auto const active = static_cast<unsigned>(std::ranges::count(used, true));
  auto const width = static_cast<unsigned>(std::bit_width(active - 1));
  auto extra = (1U << width) - active;
  std::array<unsigned, direct> codes{};
  unsigned next = 0;
  unsigned last = 0;
  for (unsigned i = 0; i < direct; ++i) {
    if (!used.at(i) && extra != 0) {
      used.at(i) = true;
      --extra;
    }
    if (used.at(i)) {
      codes.at(i) = next++;
      last = i;
    }
  }
  auto const wide = data.size() >= 1024;
  auto const header = wide ? 5U : 3U;
  auto const offset = output.size();
  output.resize(offset + header);
  output.push_back(static_cast<std::byte>(127 + last));
  for (unsigned i = 0; i < last; i += 2) {
    unsigned const high = used.at(i) ? 16U : 0U;
    auto const low = static_cast<unsigned>(i + 1 < last && used.at(i + 1));
    output.push_back(static_cast<std::byte>(high | low));
  }
  auto const jump = output.size();
  if (wide) { output.resize(jump + 6); }
  auto const streams = wide ? 4U : 1U;
  auto const segment = (data.size() + streams - 1) / streams;
  auto remaining = data;
  for (unsigned stream = 0; stream < streams; ++stream) {
    auto const part = remaining.first(std::min(segment, remaining.size()));
    auto const start = output.size();
    fse::bit_writer bits(output);
    for (auto symbol : std::views::reverse(part)) { bits.put(codes.at(std::to_integer<unsigned>(symbol)), width); }
    bits.put(1, 1);
    bits.finish();
    if (stream + 1 < streams) {
      auto const length = support::write_u16_le(static_cast<std::uint16_t>(output.size() - start));
      std::ranges::copy(length, std::span(output).subspan(jump + (2 * std::size_t{ stream })).begin());
    }
    remaining = remaining.subspan(part.size());
  }
  auto const stored = output.size() - offset - header;
  if (stored >= data.size()) {
    output.resize(offset);
    raw_literals(output, data, false);
    return;
  }
  auto const fields =
    (static_cast<std::uint64_t>(stored) << (wide ? 22U : 14U)) | (data.size() << 4U) | (wide ? 14U : 2U);
  auto const fields_le = support::write_le(fields);
  std::ranges::copy(std::span(fields_le).first(header), std::span(output).subspan(offset).begin());
}

// NOLINTEND(cppcoreguidelines-avoid-magic-numbers,readability-magic-numbers)

struct inverse
{
  std::array<fse::state_entry, 1U << literals_default.log_> rows_{};
  unsigned log_{};
  unsigned state_{};
  bool initial_ = true;

  auto load(fse::distribution const &distribution) noexcept -> status
  {
    fse::transitions table;
    auto const built = table.build(distribution, 0);
    if (!built.has_value()) { return built; }
    log_ = distribution.log_;
    std::ranges::copy(std::span(table.rows_).first(distribution.size()), rows_.begin());
    return status::success();
  }

  // With at most 64 predefined states the inverse is a bounded search
  // for the one row covering the state of the following symbol.
  auto put(unsigned symbol, fse::bit_writer &bits) -> bool
  {
    for (unsigned row = 0; row < (1U << log_); ++row) {
      auto const &entry = rows_.at(row);
      if (std::to_integer<unsigned>(entry.symbol_) != symbol) { continue; }
      if (!initial_) {
        if (state_ < entry.base_ || state_ - entry.base_ >= (1U << entry.bits_)) { continue; }
        bits.put(state_ - entry.base_, entry.bits_);
      }
      initial_ = false;
      state_ = row;
      return true;
    }
    return false;
  }
};

struct sequence_code
{
  unsigned literals_{};
  unsigned match_{};
  unsigned offset_{};
};

inline auto code(auto const &bases, unsigned length) -> std::size_t
{ return static_cast<std::size_t>(std::ranges::upper_bound(bases, length) - bases.begin() - 1); }

inline void put_extra(fse::bit_writer &bits, unsigned value, unsigned width)
{
  if (width > fse::max_log) {
    bits.put(value, fse::max_log);
    value >>= fse::max_log;
    width -= fse::max_log;
  }
  bits.put(value, width);
}

inline auto pack_sequences(buffer &output, std::span<sequence_code const> sequences) -> status
{
  constexpr unsigned short_count = 128;
  constexpr unsigned long_count = 0x7f00;
  auto const size = sequences.size();
  if (size < short_count) {
    append<1>(output, size);
  } else if (size < long_count) {
    append<1>(output, (size >> octet) + short_count);
    append<1>(output, size);
  } else {
    append<1>(output, alphabet - 1);
    append<2>(output, size - long_count);
  }
  if (size == 0) { return status::success(); }
  output.push_back(std::byte{});// all three FSE distributions are predefined
  inverse lit_code;
  inverse match_code;
  inverse offset_code;
  if (!lit_code.load(literals_default).has_value() || !match_code.load(matches_default).has_value()
      || !offset_code.load(offsets_default).has_value()) {
    return status::fail({ errc::invalid_state, field::normalized_counts });
  }
  fse::bit_writer bits(output);
  for (auto const &item : std::views::reverse(sequences)) {
    auto const literal = code(literal_base, item.literals_);
    auto const match = code(match_base, item.match_);
    auto const offset = fse::floor_log(item.offset_);
    if (!offset_code.put(offset, bits) || !match_code.put(static_cast<unsigned>(match), bits)
        || !lit_code.put(static_cast<unsigned>(literal), bits)) {
      return status::fail({ errc::invalid_state, field::entropy_state });
    }
    put_extra(bits, item.literals_ - literal_base.at(literal), literal_bits.at(literal));
    put_extra(bits, item.match_ - match_base.at(match), match_bits.at(match));
    put_extra(bits, item.offset_, offset);
  }
  bits.put(match_code.state_, match_code.log_);
  bits.put(offset_code.state_, offset_code.log_);
  bits.put(lit_code.state_, lit_code.log_);
  bits.put(1, 1);
  bits.finish();
  return status::success();
}

inline auto pack(bytes input, bytes prefix, buffer &output) -> status
{
  lz77::bounded_matcher<max_block, max_block> matcher(input, prefix);
  buffer literals;
  std::vector<sequence_code> sequences;
  unsigned length = 0;
  matcher.parse([&](lz77::token const &item) -> void {
    if (item.distance_ == 0) {
      literals.push_back(item.literal_);
      ++length;
    } else {
      sequences.push_back({ .literals_ = length,
        .match_ = static_cast<unsigned>(item.length_),
        .offset_ = static_cast<unsigned>(item.distance_) + 3 });
      length = 0;
    }
  });
  pack_literals(output, literals);
  return pack_sequences(output, sequences);
}
}// namespace dacoexec::detail::zstd
#endif
