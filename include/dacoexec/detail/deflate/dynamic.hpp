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
}// namespace dacoexec::detail::deflate
#endif// DACOEXEC_DEFLATE_DYNAMIC_HPP
