//! Greedy LZW parsing with a fixed-width dictionary per frame.
#ifndef DACOEXEC_LZW_DICTIONARY_HPP
#define DACOEXEC_LZW_DICTIONARY_HPP

#include <cstddef>
#include <cstdint>
#include <dacoexec/detail/lzw/limits.hpp>
#include <map>
#include <span>
#include <utility>

namespace dacoexec::detail::lzw {

template<class Emit> auto parse(std::span<std::byte const> input, Emit emit) -> void
{
  if (input.empty()) { return; }
  // Literals are implicit. Each edge extends a known phrase by one byte.
  std::map<std::pair<std::uint16_t, std::byte>, std::uint16_t> children;
  auto prefix = std::to_integer<std::uint16_t>(input.front());
  for (auto suffix : input.subspan(1)) {
    auto const edge = std::pair{ prefix, suffix };
    if (auto const child = children.find(edge); child != children.end()) {
      prefix = child->second;
      continue;
    }
    emit(prefix);
    if (children.size() < extension_count) {
      children.emplace(edge, static_cast<std::uint16_t>(literal_count + children.size()));
    }
    prefix = std::to_integer<std::uint16_t>(suffix);
  }
  emit(prefix);
}
}// namespace dacoexec::detail::lzw
#endif// DACOEXEC_LZW_DICTIONARY_HPP
