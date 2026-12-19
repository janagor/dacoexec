//! Length-limited Huffman construction for RFC 1951 dynamic blocks.
#ifndef DACOEXEC_DEFLATE_DYNAMIC_HPP
#define DACOEXEC_DEFLATE_DYNAMIC_HPP

#include <algorithm>
#include <array>
#include <compare>
#include <cstddef>
#include <cstdint>
#include <dacoexec/detail/deflate/bits.hpp>
#include <dacoexec/detail/deflate/codes.hpp>
#include <dacoexec/detail/deflate/huffman.hpp>
#include <dacoexec/detail/lz77/matcher.hpp>
#include <dacoexec/error.hpp>
#include <iterator>
#include <span>
#include <vector>

namespace dacoexec::detail::deflate {
inline constexpr unsigned max_header_bits = 7;

struct package_item
{
  std::uint64_t weight_;
  unsigned symbol_;
  bool paired_ = false;

  // A package inherits its smallest symbol. Merge leaves first on exact ties.
  auto operator<=>(package_item const &) const = default;
};

using package_list = std::vector<package_item>;

// Pairs of adjacent sorted items have nondecreasing weights. Equal pair
// weights require all four weights to agree, so the symbol order also holds.
[[nodiscard]] inline auto merge_level(package_list const &leaves, package_list const &previous) -> package_list
{
  package_list pairs;
  pairs.reserve(previous.size() / 2);
  for (std::size_t i = 1; i < previous.size(); i += 2) {
    auto const &left = previous.at(i - 1);
    auto const &right = previous.at(i);
    pairs.push_back(
      { .weight_ = left.weight_ + right.weight_, .symbol_ = std::min(left.symbol_, right.symbol_), .paired_ = true });
  }
  package_list result;
  result.reserve(leaves.size() + pairs.size());
  std::ranges::merge(leaves, pairs, std::back_inserter(result));
  return result;
}

// Binary package-merge. The cheapest 2n-2 half-units at the top pay for
// n-1 units. Each selected pair unpacks to the next two items of the
// preceding list, so a prefix count replaces explicit back-pointers.
template<std::size_t size>
[[nodiscard]] auto package_merge(std::array<unsigned, size> const &counts, unsigned limit) -> std::array<unsigned, size>
{
  std::array<unsigned, size> widths{};
  package_list leaves;
  for (unsigned symbol = 0; symbol < size; ++symbol) {
    if (counts.at(symbol) != 0) { leaves.push_back({ .weight_ = counts.at(symbol), .symbol_ = symbol }); }
  }
  if (limit == 0 || limit > max_code_bits || leaves.size() > (1U << limit)) {
    throw exception(errc::invalid_argument, "Infeasible DEFLATE width limit");
  }
  if (leaves.empty()) { return widths; }
  if (leaves.size() == 1) {
    widths.at(leaves.front().symbol_) = 1;
    return widths;
  }
  std::ranges::sort(leaves);
  std::vector<package_list> levels;
  auto const depth = std::min<std::size_t>(limit, leaves.size() - 1);
  levels.reserve(depth);
  levels.push_back(leaves);
  while (levels.size() < depth) { levels.push_back(merge_level(leaves, levels.back())); }

  auto selected = (leaves.size() - 1) * 2;
  while (!levels.empty()) {
    std::size_t children = 0;
    for (auto const &item : std::span(levels.back()).first(selected)) {
      if (item.paired_) {
        children += 2;
      } else {
        ++widths.at(item.symbol_);
      }
    }
    selected = children;
    levels.pop_back();
  }
  return widths;
}

struct data_widths
{
  std::array<unsigned, lengths.symbol_limit()> literals_{};
  std::array<unsigned, distances.symbol_limit()> distances_{};
};

[[nodiscard]] inline auto token_widths(std::span<lz77::token const> tokens) -> data_widths
{
  data_widths counts;
  ++counts.literals_.at(end_of_block);
  for (auto const &token : tokens) {
    if (token.distance_ == 0) {
      ++counts.literals_.at(std::to_integer<unsigned>(token.literal_));
    } else {
      ++counts.literals_.at(lengths.encode(static_cast<unsigned>(token.length_)).symbol_);
      ++counts.distances_.at(distances.encode(static_cast<unsigned>(token.distance_)).symbol_);
    }
  }
  return { .literals_ = package_merge(counts.literals_, max_code_bits),
    .distances_ = package_merge(counts.distances_, max_code_bits) };
}

using header_alphabet = std::array<unsigned, code_length_count>;

[[nodiscard]] inline auto header_widths(header_alphabet counts) -> header_alphabet
{
  if (std::ranges::count_if(counts, [](unsigned count) -> bool { return count != 0; }) == 1) {
    // The code-length tree must be complete. Use an unused position in
    // the mandatory part of the header so the dummy never extends HCLEN.
    auto const dummy = counts.at(code_length_order.front()) == 0 ? code_length_order.front() : code_length_order.at(1);
    counts.at(dummy) = 1;
  }
  return package_merge(counts, max_header_bits);
}

// RFC 1951 section 3.2.7. A nonzero run starts with a literal width.
// Repeats describe additional entries only, including across HLIT/HDIST.
inline void append_run(std::vector<match_code> &runs, std::span<unsigned const> run)
{
  constexpr unsigned previous = 16;
  constexpr unsigned short_zeros = 17;
  constexpr unsigned long_zeros = 18;
  constexpr unsigned long_min = 11;
  constexpr unsigned long_max = 138;
  constexpr unsigned long_bits = 7;
  constexpr unsigned repeat_max = 6;
  if (run.empty()) { return; }
  auto const value = run.front();
  auto count = run.size();
  if (value != 0) {
    runs.push_back({ .symbol_ = value, .extra_ = 0, .width_ = 0 });
    --count;
  }
  while (count >= 3) {
    if (value != 0) {
      auto const copies = static_cast<unsigned>(std::min<std::size_t>(repeat_max, count));
      runs.push_back({ .symbol_ = previous, .extra_ = copies - 3, .width_ = 2 });
      count -= copies;
    } else if (count >= long_min) {
      auto const copies = static_cast<unsigned>(std::min<std::size_t>(long_max, count));
      runs.push_back({ .symbol_ = long_zeros, .extra_ = copies - long_min, .width_ = long_bits });
      count -= copies;
    } else {
      runs.push_back({ .symbol_ = short_zeros, .extra_ = static_cast<unsigned>(count) - 3, .width_ = 3 });
      count = 0;
    }
  }
  for (std::size_t i = 0; i < count; ++i) { runs.push_back({ .symbol_ = value, .extra_ = 0, .width_ = 0 }); }
}

[[nodiscard]] inline auto encode_widths(std::span<unsigned const> widths) -> std::vector<match_code>
{
  std::vector<match_code> runs;
  runs.reserve(widths.size());
  while (!widths.empty()) {
    auto const first = widths.front();
    auto const end = std::ranges::find_if(widths, [first](unsigned value) -> bool { return value != first; });
    auto const count = static_cast<std::size_t>(end - widths.begin());
    append_run(runs, widths.first(count));
    widths = widths.subspan(count);
  }
  return runs;
}

inline constexpr unsigned min_literals = end_of_block + 1;
inline constexpr unsigned min_header = 4;

struct dynamic_header
{
  unsigned literal_size_ = lengths.symbol_limit();
  unsigned distance_size_ = distances.symbol_limit();
  unsigned header_size_ = code_length_count;
  std::vector<match_code> runs_;
  header_alphabet widths_{};

  explicit dynamic_header(data_widths const &data)
  {
    while (literal_size_ > min_literals && data.literals_.at(literal_size_ - 1) == 0) { --literal_size_; }
    while (distance_size_ > 1 && data.distances_.at(distance_size_ - 1) == 0) { --distance_size_; }
    std::array<unsigned, lengths.symbol_limit() + distances.symbol_limit()> combined{};
    std::ranges::copy(std::span(data.literals_).first(literal_size_), combined.begin());
    std::ranges::copy(
      std::span(data.distances_).first(distance_size_), std::span(combined).subspan(literal_size_).begin());
    runs_ = encode_widths(std::span(combined).first(literal_size_ + distance_size_));
    header_alphabet counts{};
    for (auto const &run : runs_) { ++counts.at(run.symbol_); }
    widths_ = header_widths(counts);
    while (header_size_ > min_header && widths_.at(code_length_order.at(header_size_ - 1)) == 0) { --header_size_; }
  }
};

struct dynamic_codes
{
  dynamic_header header_;
  huffman_tree literals_;
  huffman_tree distances_;
  huffman_tree code_lengths_;

  explicit dynamic_codes(data_widths const &data)
    : header_(data), literals_(alphabet::literal_length, data.literals_),
      distances_(alphabet::distance, data.distances_), code_lengths_(alphabet::code_length, header_.widths_)
  {}
};
}// namespace dacoexec::detail::deflate
#endif// DACOEXEC_DEFLATE_DYNAMIC_HPP
