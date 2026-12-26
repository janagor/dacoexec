//! Cyclic Burrows-Wheeler transform without a sentinel.
#ifndef DACOEXEC_BWT_TRANSFORM_HPP
#define DACOEXEC_BWT_TRANSFORM_HPP

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <dacoexec/detail/bwt/inverse.hpp>
#include <dacoexec/error.hpp>
#include <dacoexec/result.hpp>
#include <span>
#include <vector>

namespace dacoexec::detail::bwt {
using indices = std::vector<std::uint32_t>;

inline auto check_size(std::size_t size) -> void
{
  if (size > block_limit) { throw exception(errc::invalid_argument, "BWT block exceeds 16 MiB"); }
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

// Internal sorter. Callers validate size against block_limit before narrowing.
[[nodiscard]] inline auto rotation_order(std::span<std::byte const> input) -> indices
{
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

inline auto emit_column(std::span<std::byte const> input, indices const &order, auto emit) -> std::uint32_t
{
  std::uint32_t row = 0;
  std::uint32_t primary = 0;
  for (auto offset : order) {
    if (offset == 0) { primary = row; }
    emit(offset == 0 ? input.back() : input.subspan(offset - 1).front());
    ++row;
  }
  return primary;
}

[[nodiscard]] inline auto transform_block(std::span<std::byte const> input) -> block
{
  auto const order = rotation_order(input);
  block output;
  output.last_column_.reserve(input.size());
  output.primary_index_ =
    emit_column(input, order, [&](std::byte value) -> void { output.last_column_.push_back(value); });
  return output;
}

[[nodiscard]] inline auto write_column(std::span<std::byte const> input, std::span<std::byte> output)
  -> result<std::uint32_t>
{
  using outcome = result<std::uint32_t>;
  if (input.size() > block_limit) { return outcome::fail({ errc::invalid_argument, field::plain_size }); }
  if (output.size() < input.size()) { return outcome::fail({ errc::capacity_exceeded, field::output }); }
  auto next = output.begin();
  return outcome::success(emit_column(input, rotation_order(input), [&](std::byte value) -> void { *next++ = value; }));
}

[[nodiscard]] inline auto transform(std::span<std::byte const> input) -> block
{
  check_size(input.size());
  return transform_block(input);
}

}// namespace dacoexec::detail::bwt
#endif// DACOEXEC_BWT_TRANSFORM_HPP
