//! Greedy LZ78 parsing with index zero reserved for the empty prefix.
#ifndef DACOEXEC_LZ78_DICTIONARY_HPP
#define DACOEXEC_LZ78_DICTIONARY_HPP

#include <cstddef>
#include <cstdint>
#include <limits>
#include <map>
#include <span>
#include <utility>

namespace dacoexec::detail::lz78 {
inline constexpr auto last_index = std::numeric_limits<std::uint16_t>::max();

class dictionary
{
  std::map<std::pair<std::uint16_t, std::byte>, std::uint16_t> children_;

public:
  [[nodiscard]] auto empty() const noexcept -> bool { return children_.empty(); }

  // Return an existing child, or insert the missing phrase and return zero
  // so that the next phrase starts at the root. Callers supply a known parent.
  [[nodiscard]] auto extend(std::uint16_t parent, std::byte suffix) -> std::uint16_t
  {
    auto const next = static_cast<std::uint16_t>(children_.size() + 1);
    auto const [child, inserted] = children_.try_emplace(std::pair{ parent, suffix }, next);
    if (!inserted) { return child->second; }
    if (next == last_index) { children_.clear(); }
    return 0;
  }
};

// Emit complete pairs. A nonzero return value is the final known prefix.
template<class Emit> [[nodiscard]] auto parse(std::span<std::byte const> input, Emit emit) -> std::uint16_t
{
  dictionary phrases;
  std::uint16_t prefix = 0;
  for (auto value : input) {
    auto const child = phrases.extend(prefix, value);
    if (child == 0) { emit(prefix, value); }
    prefix = child;
  }
  return prefix;
}
}// namespace dacoexec::detail::lz78
#endif// DACOEXEC_LZ78_DICTIONARY_HPP
