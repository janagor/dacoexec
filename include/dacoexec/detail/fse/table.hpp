//! RFC 8878 FSE symbol placement for standalone FSE blocks.
#ifndef DACOEXEC_FSE_TABLE_HPP
#define DACOEXEC_FSE_TABLE_HPP

#include <cstddef>
#include <dacoexec/detail/fse/counts.hpp>
#include <vector>

namespace dacoexec::detail::fse {
[[nodiscard]] inline auto spread(distribution const &freq) -> std::vector<std::byte>
{
  if (!freq.valid()) { invalid(); }
  auto const size = freq.size();
  std::vector<std::byte> symbols(size);
  auto limit = size;
  for (std::size_t i = 0; i < freq.counts_.size(); ++i) {
    if (freq.counts_.at(i) == -1) { symbols.at(--limit) = static_cast<std::byte>(i); }
  }
  // An odd step visits every position once modulo the power-of-two size.
  constexpr unsigned divisor = 8;
  auto const step = (size / 2) + (size / divisor) + 3;
  unsigned position = 0;
  for (std::size_t i = 0; i < freq.counts_.size(); ++i) {
    for (int j = 0; j < freq.counts_.at(i); ++j) {
      symbols.at(position) = static_cast<std::byte>(i);
      position = (position + step) & (size - 1);
      while (position >= limit) { position = (position + step) & (size - 1); }
    }
  }
  return symbols;
}
}// namespace dacoexec::detail::fse
#endif// DACOEXEC_FSE_TABLE_HPP
