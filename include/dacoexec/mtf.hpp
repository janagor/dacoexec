//! \file
//! Reversible move-to-front transform for unframed byte blocks.
#ifndef DACOEXEC_MTF_HPP
#define DACOEXEC_MTF_HPP

#include <cstddef>
#include <dacoexec/detail/mtf/list.hpp>
#include <span>
#include <vector>

namespace dacoexec::mtf {
//! Emit each symbol's zero-based rank, starting with symbols in ascending order.
[[nodiscard]] inline auto encode(std::span<std::byte const> input) -> std::vector<std::byte>
{
  detail::mtf::list symbols;
  std::vector<std::byte> ranks;
  ranks.reserve(input.size());
  for (auto symbol : input) { ranks.push_back(symbols.encode(symbol)); }
  return ranks;
}

//! Restore one independently encoded block. Every byte is a valid rank.
[[nodiscard]] inline auto decode(std::span<std::byte const> ranks) -> std::vector<std::byte>
{
  detail::mtf::list symbols;
  std::vector<std::byte> output;
  output.reserve(ranks.size());
  for (auto rank : ranks) { output.push_back(symbols.decode(rank)); }
  return output;
}
}// namespace dacoexec::mtf
#endif// DACOEXEC_MTF_HPP
