//! Greedy LZ77 parse over a block and an optional preceding byte window.
#ifndef DACOEXEC_LZ77_MATCHER_HPP
#define DACOEXEC_LZ77_MATCHER_HPP

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <dacoexec/error.hpp>
#include <limits>
#include <map>
#include <span>
#include <vector>

namespace dacoexec::detail::lz77 {
inline constexpr std::size_t window_size = 32768;
inline constexpr std::size_t min_length = 3;
inline constexpr std::size_t max_length = 258;
inline constexpr std::size_t search_budget = 64;

// Literals consume one byte and have distance zero.
struct token
{
  std::byte literal_{};
  std::size_t length_ = 1;
  std::size_t distance_ = 0;

  auto operator==(token const &) const -> bool = default;
};

template<std::size_t window, std::size_t longest> class bounded_matcher
{
  static constexpr auto absent = std::numeric_limits<std::size_t>::max();
  std::span<std::byte const> history_;
  std::span<std::byte const> input_;
  std::size_t end_;

  // Exact prefix keys keep collisions from spending the search budget.
  std::map<std::uint32_t, std::size_t> newest_;
  std::vector<std::size_t> previous_;

  [[nodiscard]] auto at(std::size_t position) const noexcept -> std::byte
  {
    return position < history_.size() ? history_.subspan(position).front()
                                      : input_.subspan(position - history_.size()).front();
  }

  [[nodiscard]] auto prefix(std::size_t position) const noexcept -> std::uint32_t
  {
    constexpr unsigned byte_bits = 8;
    std::uint32_t key = 0;
    for (std::size_t i = 0; i < min_length; ++i) {
      key = (key << byte_bits) | std::to_integer<std::uint32_t>(at(position + i));
    }
    return key;
  }

  auto insert(std::size_t position) -> void
  {
    if (end_ - position < min_length) { return; }
    // Search happens before eviction, so the maximum distance is still available.
    if (position >= window) {
      auto const expired = position - window;
      auto const head = newest_.find(prefix(expired));
      if (head->second == expired) { newest_.erase(head); }
    }
    auto const [head, inserted] = newest_.try_emplace(prefix(position), position);
    previous_.at(position % window) = inserted ? absent : head->second;
    head->second = position;
  }

  [[nodiscard]] auto best(std::size_t position) const -> token
  {
    token result{ .literal_ = at(position) };
    auto const limit = std::min(longest, end_ - position);
    if (limit < min_length) { return result; }
    auto const head = newest_.find(prefix(position));
    if (head == newest_.end()) { return result; }

    auto candidate = head->second;
    for (std::size_t count = 0; count < search_budget && candidate != absent && position - candidate <= window;
      ++count) {
      // Comparing against the input itself naturally handles overlapping copies.
      auto length = min_length;
      while (length < limit && at(candidate + length) == at(position + length)) { ++length; }
      if (length > result.length_) {
        result = { .length_ = length, .distance_ = position - candidate };
        if (length == limit) { break; }
      }
      candidate = previous_.at(candidate % window);
    }
    return result;
  }

public:
  bounded_matcher(std::span<std::byte const> input, std::span<std::byte const> history)
    : history_(history.last(std::min(history.size(), window))), input_(input), end_(input.size())
  {
    if (end_ > absent - history_.size()) { throw exception(errc::numeric_overflow, "LZ77 input too large"); }
    end_ += history_.size();
    previous_.resize(std::min(end_, window));
  }

  template<class Emit> auto parse(Emit emit) -> void
  {
    newest_.clear();
    // Prefixes beginning in the last two history bytes may extend into this block.
    std::size_t position = 0;
    while (position < history_.size()) { insert(position++); }
    while (position < end_) {
      auto const next = best(position);
      emit(next);
      auto const stop = position + next.length_;
      while (position < stop) { insert(position++); }
    }
  }
};

using matcher = bounded_matcher<window_size, max_length>;
}// namespace dacoexec::detail::lz77

#endif// DACOEXEC_LZ77_MATCHER_HPP
