//! Greedy LZW parsing. Wire formats choose the first extension and code packing.
#ifndef DACOEXEC_LZW_DICTIONARY_HPP
#define DACOEXEC_LZW_DICTIONARY_HPP
#include <cstddef>
#include <cstdint>
#include <dacoexec/detail/lzw/limits.hpp>
#include <map>
#include <optional>
#include <span>
#include <utility>

namespace dacoexec::detail::lzw {
class encoder_dictionary
{
  std::map<std::pair<std::uint16_t, std::byte>, std::uint16_t> children_;
  unsigned first_;
  std::optional<std::uint16_t> prefix_;

public:
  explicit encoder_dictionary(unsigned first = literal_count) : first_(first) {}

  auto push(std::byte suffix) -> std::optional<std::uint16_t>
  {
    auto const previous = prefix_;
    if (previous) {
      auto const edge = std::pair{ *previous, suffix };
      if (auto const child = children_.find(edge); child != children_.end()) {
        prefix_ = child->second;
        return {};
      }
      auto const next = first_ + children_.size();
      if (next < code_count) { children_.emplace(edge, static_cast<std::uint16_t>(next)); }
    }
    prefix_ = std::to_integer<std::uint16_t>(suffix);
    return previous;
  }

  [[nodiscard]] auto pending() const noexcept -> std::optional<std::uint16_t> { return prefix_; }
};

template<class Emit> auto parse(std::span<std::byte const> input, Emit emit) -> void
{
  encoder_dictionary dictionary;
  for (auto const value : input) {
    if (auto const code = dictionary.push(value)) { emit(*code); }
  }
  if (auto const last = dictionary.pending()) { emit(*last); }
}
}// namespace dacoexec::detail::lzw
#endif
