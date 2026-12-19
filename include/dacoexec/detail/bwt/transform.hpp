//! Cyclic Burrows-Wheeler transform without a sentinel.
#ifndef DACOEXEC_BWT_TRANSFORM_HPP
#define DACOEXEC_BWT_TRANSFORM_HPP

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <dacoexec/error.hpp>
#include <ranges>
#include <span>
#include <vector>

namespace dacoexec::detail::bwt {
inline constexpr std::size_t block_limit = std::size_t{ 16 } * 1024U * 1024U;
inline constexpr std::uint32_t alphabet_size = 256;
using indices = std::vector<std::uint32_t>;

inline auto check_size(std::size_t size) -> void
{
  if (size > block_limit) { throw exception(errc::invalid_argument, "BWT block exceeds 16 MiB"); }
}

// Convert bucket sizes to insertion cursors.
inline auto cumulative_starts(std::span<std::uint32_t> buckets) -> void
{
  std::uint32_t sum = 0;
  for (auto &count : buckets) {
    auto const size = count;
    count = sum;
    sum += size;
  }
}

inline auto prepare_buckets(indices const &ranks, indices &counts, std::uint32_t classes) -> void
{
  auto buckets = std::span(counts).first(classes);
  std::ranges::fill(buckets, 0U);
  for (auto rank : ranks) { ++counts.at(rank); }
  cumulative_starts(buckets);
}

// Sort by prefix rank with ascending start offsets within each bucket.
inline auto sort_offsets(indices const &ranks, indices &order, indices &counts, std::uint32_t classes) -> void
{
  prepare_buckets(ranks, counts, classes);
  for (std::uint32_t i = 0; i < ranks.size(); ++i) { order.at(counts.at(ranks.at(i))++) = i; }
}

[[nodiscard]] inline auto rotation_order(std::span<std::byte const> input) -> indices
{
  check_size(input.size());
  if (input.empty()) { return {}; }

  auto const size = static_cast<std::uint32_t>(input.size());
  indices order(size);
  indices ranks(size);
  indices scratch(size);
  indices counts(std::max(size, alphabet_size));
  std::ranges::transform(
    input, ranks.begin(), [](std::byte value) -> std::uint32_t { return std::to_integer<std::uint32_t>(value); });
  sort_offsets(ranks, order, counts, alphabet_size);

  std::uint32_t classes = alphabet_size;
  for (std::uint32_t width = 1; width < size; width *= 2) {
    // Shifting the previous order backwards by width sorts the second
    // half of each doubled prefix. Stably count-sort on the first half.
    prepare_buckets(ranks, counts, classes);
    for (auto offset : order) {
      auto const start = offset < width ? offset + size - width : offset - width;
      scratch.at(counts.at(ranks.at(start))++) = start;
    }
    order.swap(scratch);

    auto const previous_classes = classes;
    classes = 1;
    scratch.at(order.front()) = 0;
    for (std::uint32_t i = 1; i < size; ++i) {
      auto const prev = order.at(i - 1);
      auto const curr = order.at(i);
      if (ranks.at(prev) != ranks.at(curr) || ranks.at((prev + width) % size) != ranks.at((curr + width) % size)) {
        ++classes;
      }
      scratch.at(curr) = classes - 1;
    }
    ranks.swap(scratch);
    if (classes == size) { return order; }
    // Once doubling splits no classes, longer prefixes cannot split them either.
    // The initial byte ranks may have gaps, so compare only compact ranks.
    if (width > 1 && classes == previous_classes) { break; }
  }

  // Periodic rotations can remain equal after the last cyclic shift.
  sort_offsets(ranks, order, counts, classes);
  return order;
}

struct block
{
  std::vector<std::byte> last_column_;
  std::uint32_t primary_index_{};
};

[[nodiscard]] inline auto transform(std::span<std::byte const> input) -> block
{
  auto const order = rotation_order(input);
  block result;
  result.last_column_.reserve(input.size());
  for (auto offset : order) {
    if (offset == 0) { result.primary_index_ = static_cast<std::uint32_t>(result.last_column_.size()); }
    result.last_column_.push_back(offset == 0 ? input.back() : input.subspan(offset - 1).front());
  }
  return result;
}

[[nodiscard]] inline auto inverse(std::span<std::byte const> last_column, std::uint32_t primary_index)
  -> std::vector<std::byte>
{
  check_size(last_column.size());
  if (last_column.empty() ? primary_index != 0 : primary_index >= last_column.size()) {
    throw exception(errc::invalid_argument, "BWT primary row out of range");
  }

  std::array<std::uint32_t, alphabet_size> starts{};
  indices occurrences;
  occurrences.reserve(last_column.size());
  for (auto symbol : last_column) { occurrences.push_back(starts.at(std::to_integer<std::size_t>(symbol))++); }
  cumulative_starts(starts);

  std::vector<std::byte> output(last_column.size());
  // Match equal bytes in occurrence order. Periodic inputs may return to
  // the primary row early, so use the output length to end the walk.
  auto row = primary_index;
  for (auto &symbol : output | std::views::reverse) {
    symbol = last_column.subspan(row).front();
    row = starts.at(std::to_integer<std::size_t>(symbol)) + occurrences.at(row);
  }
  return output;
}
}// namespace dacoexec::detail::bwt
#endif// DACOEXEC_BWT_TRANSFORM_HPP
