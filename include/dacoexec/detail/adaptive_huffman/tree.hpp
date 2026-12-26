//! Frame-local FGK model. A node's index is its current order number.
#ifndef DACOEXEC_ADAPTIVE_HUFFMAN_TREE_HPP
#define DACOEXEC_ADAPTIVE_HUFFMAN_TREE_HPP
#include <array>
#include <cstddef>
#include <cstdint>
#include <utility>

namespace dacoexec::detail::adaptive_huffman {
class tree
{
public:
  using index = std::uint16_t;
  static constexpr index alphabet = 256;
  static constexpr index root = 2 * alphabet;
  static constexpr index none = root + 1;

  struct node
  {
    std::uint32_t weight_ = 0;
    index parent_ = none;
    index left_ = none;
    index right_ = none;
    index symbol_ = none;

    [[nodiscard]] auto leaf() const noexcept -> bool { return left_ == none; }
  };

  tree() noexcept { symbols_.fill(none); }

  // Slots come only from the root, NYT, symbols or a non-leaf's children.
  // Never use an untrusted byte as a node index.
  [[nodiscard]] auto at(index number) const noexcept -> node const & { return nodes_.at(number); }

  [[nodiscard]] auto nyt() const noexcept -> index { return nyt_; }

  [[nodiscard]] auto find(std::byte value) const noexcept -> index
  { return symbols_.at(std::to_integer<unsigned>(value)); }

  // At most 16 MiB per frame. Even the root count fits in uint32_t.
  auto observe(std::byte value) noexcept -> void
  {
    auto number = find(value);
    if (number == none) { number = split(value); }
    while (number != none) {
      auto const leader = highest_equal(number);
      if (leader != number && leader != at(number).parent_) {
        // Parent links refer to slots. Only the subtrees occupying them change.
        std::swap(nodes_.at(number), nodes_.at(leader));
        std::swap(nodes_.at(number).parent_, nodes_.at(leader).parent_);
        reindex(number);
        reindex(leader);
        number = leader;
      }
      ++nodes_.at(number).weight_;
      number = at(number).parent_;
    }
  }

private:
  std::array<node, none> nodes_{};
  std::array<index, alphabet> symbols_{};
  index nyt_ = root;

  // A split requires an unseen symbol. Before the last insertion there
  // are at most 255 symbols and the two slots below NYT are always free.
  auto split(std::byte value) noexcept -> index
  {
    auto &branch = nodes_.at(nyt_);
    auto const symbol = std::to_integer<index>(value);
    auto const right = static_cast<index>(nyt_ - 1);
    auto const left = static_cast<index>(nyt_ - 2);
    branch.weight_ = 1;
    branch.left_ = left;
    branch.right_ = right;
    nodes_.at(left).parent_ = nyt_;
    nodes_.at(right) = { .weight_ = 1, .parent_ = nyt_, .symbol_ = symbol };
    symbols_.at(symbol) = right;
    nyt_ = left;
    return branch.parent_;
  }

  // The sibling property keeps equal weights contiguous in order.
  [[nodiscard]] auto highest_equal(index number) const noexcept -> index
  {
    auto const weight = at(number).weight_;
    if (number == root || at(number + 1).weight_ != weight) { return number; }
    index lower = number + 1;
    index upper = none;
    while (lower + 1 < upper) {
      auto const middle = static_cast<index>((lower + upper) / 2);
      if (at(middle).weight_ == weight) {
        lower = middle;
      } else {
        upper = middle;
      }
    }
    return lower;
  }

  auto reindex(index number) noexcept -> void
  {
    auto const &entry = at(number);
    if (entry.leaf()) {
      symbols_.at(entry.symbol_) = number;
    } else {
      nodes_.at(entry.left_).parent_ = number;
      nodes_.at(entry.right_).parent_ = number;
    }
  }
};
}// namespace dacoexec::detail::adaptive_huffman
#endif
