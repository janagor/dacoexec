//! Move-to-front permutation for one byte block.
#ifndef DACOEXEC_MTF_LIST_HPP
#define DACOEXEC_MTF_LIST_HPP

#include <algorithm>
#include <array>
#include <cstddef>
#include <iterator>
#include <span>

namespace dacoexec::detail::mtf {
class list
{
  static constexpr std::size_t alphabet_size = 256;
  using permutation = std::array<std::byte, alphabet_size>;
  permutation symbols_{};

  auto move_to_front(permutation::iterator selected) noexcept -> void
  {
    auto const symbol = *selected;
    std::move_backward(symbols_.begin(), selected, std::next(selected));
    symbols_.front() = symbol;
  }

public:
  list() noexcept
  {
    std::size_t value = 0;
    for (auto &symbol : symbols_) { symbol = static_cast<std::byte>(value++); }
  }

  [[nodiscard]] auto symbols() const noexcept -> std::span<std::byte const> { return symbols_; }

  [[nodiscard]] auto encode(std::byte symbol) noexcept -> std::byte
  {
    // If no earlier byte matches, the permutation guarantees the last
    // position. Keep the search result visibly within the array.
    // NOLINTNEXTLINE(readability-qualified-auto) An array iterator need not be a pointer.
    auto const selected = std::ranges::find(symbols_.begin(), std::prev(symbols_.end()), symbol);
    auto const rank = static_cast<std::byte>(std::distance(symbols_.begin(), selected));
    move_to_front(selected);
    return rank;
  }

  [[nodiscard]] auto decode(std::byte rank) noexcept -> std::byte
  {
    move_to_front(std::next(symbols_.begin(), std::to_integer<std::ptrdiff_t>(rank)));
    return symbols_.front();
  }
};
}// namespace dacoexec::detail::mtf
#endif// DACOEXEC_MTF_LIST_HPP
