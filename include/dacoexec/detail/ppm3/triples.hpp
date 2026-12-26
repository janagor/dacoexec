//! Compact binary radix tree for the first 16384 distinct three-byte histories.
#ifndef DACOEXEC_PPM3_TRIPLES_HPP
#define DACOEXEC_PPM3_TRIPLES_HPP
#include <algorithm>
#include <array>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <dacoexec/detail/model/contexts.hpp>
#include <dacoexec/detail/ppm/distribution.hpp>
#include <span>

namespace dacoexec::detail::ppm3 {
inline constexpr std::size_t row_limit = 16384;

class triples
{
  using index = std::uint16_t;

  struct node
  {
    std::uint32_t key_ = 0;
    std::uint32_t mask_ = 0;
    std::array<index, 2> links_{};

    auto child(std::uint32_t key) noexcept -> index & { return links_.at((key & mask_) != 0 ? 1 : 0); }
  };

  using nodes = model::row_storage<node>;
  using rows = model::row_storage<ppm::context>;
  index root_ = 0;
  index size_ = 0;

public:
  [[nodiscard]] static constexpr auto bytes(std::size_t size) noexcept -> std::size_t
  {
    auto const capacity = std::min(size, row_limit);
    return nodes::bytes(2 * capacity) + rows::bytes(capacity);
  }

  [[nodiscard]] auto count() const noexcept -> std::size_t { return size_; }

  // Only called after at least three input symbols. Branch masks decrease
  // strictly along each path, so each pass takes at most 24 branches.
  auto current(std::span<std::byte> storage, std::size_t size, std::uint32_t key) noexcept -> ppm::context *
  {
    auto const capacity = std::min(size, row_limit);
    auto const values = storage.subspan(nodes::bytes(2 * capacity));
    auto const get = [storage](index slot) noexcept -> node & { return nodes::get(storage, slot, false); };
    auto *entry = &root_;
    std::uint32_t mask = 0;
    if (size_ != 0) {
      auto cursor = root_;
      while (get(cursor).mask_ != 0) { cursor = get(cursor).child(key); }
      auto const &leaf = get(cursor);
      if (leaf.key_ == key) { return &rows::get(values, cursor / 2U, false); }
      if (size_ >= capacity) { return nullptr; }
      mask = std::bit_floor(leaf.key_ ^ key);
      while (get(*entry).mask_ > mask) { entry = &get(*entry).child(key); }
    }
    // Even slots are leaves and identify context rows. Inserting a new
    // distinct leaf after the first also consumes one odd branch slot.
    auto const fresh = static_cast<index>(2U * size_);
    nodes::get(storage, fresh, true).key_ = key;
    if (size_ != 0) {
      auto const split = static_cast<index>(fresh - 1U);
      auto &branch = nodes::get(storage, split, true);
      branch.mask_ = mask;
      branch.child(key) = fresh;
      branch.child(key ^ mask) = *entry;
      *entry = split;
    }
    return &rows::get(values, size_++, true);
  }
};
}// namespace dacoexec::detail::ppm3
#endif
