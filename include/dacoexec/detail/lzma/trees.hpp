//! A single LZMA decision tree traversal drives both directions.
//! Readers return the observed decision. Writers take the requested one.
#ifndef DACOEXEC_DETAIL_LZMA_TREES_HPP
#define DACOEXEC_DETAIL_LZMA_TREES_HPP
#include <bit>
#include <dacoexec/detail/lzma/model.hpp>

namespace dacoexec::detail::lzma {
// NOLINTBEGIN(cppcoreguidelines-avoid-magic-numbers,readability-magic-numbers) LZMA coding constants.
template<unsigned width> inline auto tree(auto &coder, unsigned base, unsigned target) -> unsigned
{
  unsigned node = 1;
  for (auto bit = width; bit != 0; --bit) {
    auto const one = coder.bit(base + node, ((target >> (bit - 1)) & 1U) != 0);
    node = (2 * node) + static_cast<unsigned>(one);
  }
  return node - (1U << width);
}

struct branch
{
  unsigned base_;
  unsigned width_;
};

inline auto reverse_tree(auto &coder, branch path, unsigned target) -> unsigned
{
  auto const [base, width] = path;
  unsigned node = 1;
  unsigned result = 0;
  for (unsigned bit = 0; bit < width; ++bit) {
    auto const one = static_cast<unsigned>(coder.bit(base + node, ((target >> bit) & 1U) != 0));
    node = (2 * node) + one;
    result |= one << bit;
  }
  return result;
}

inline auto length(auto &coder, unsigned base, unsigned position, unsigned target) -> unsigned
{
  if (!coder.bit(base, target >= 10)) { return 2 + tree<3>(coder, base + 2 + (8 * position), target - 2); }
  if (!coder.bit(base + 1, target >= 18)) { return 10 + tree<3>(coder, base + 130 + (8 * position), target - 10); }
  return 18 + tree<8>(coder, base + 258, target - 18);
}

inline auto slot_of(std::uint32_t value) noexcept -> unsigned
{
  if (value < 4) { return value; }
  auto const highest = static_cast<unsigned>(std::bit_width(value)) - 1;
  return (2 * highest) + ((value >> (highest - 1)) & 1U);
}

inline auto distance_code(auto &coder, unsigned size, command requested) -> std::uint32_t
{
  auto const target = requested.marker_ ? end_distance : requested.distance_ - 1;
  auto const group = std::min(size - 2, 3U);
  auto const slot = tree<6>(coder, slot_tree + (group * 64), slot_of(target));
  if (slot < 4) { return slot; }
  auto const width = (slot / 2) - 1;
  auto const base = (2U + (slot & 1U)) << width;
  if (slot < 14) {
    return base + reverse_tree(coder, { .base_ = special_tree + base - slot - 1, .width_ = width }, target);
  }
  std::uint32_t high = 0;
  for (auto bit = width; bit > 4; --bit) {
    high = (high << 1U) | static_cast<unsigned>(coder.direct(((target >> (bit - 1)) & 1U) != 0));
  }
  return base + (high << 4U) + reverse_tree(coder, { .base_ = align_tree, .width_ = 4 }, target);
}

inline auto literal(auto &coder, model const &state, std::byte target) -> std::byte
{
  auto const base = state.literal_base();
  auto matched = state.state_.state_ >= 7;
  auto const previous = matched ? std::to_integer<unsigned>(state.history_.behind(state.state_.recent_.front())) : 0U;
  unsigned node = 1;
  for (unsigned bit = octet; bit != 0; --bit) {
    auto const expected = (previous >> (bit - 1)) & 1U;
    auto const branch = matched ? (1 + expected) * 256 : 0;
    auto const one = coder.bit(base + branch + node, ((std::to_integer<unsigned>(target) >> (bit - 1)) & 1U) != 0);
    node = (2 * node) + static_cast<unsigned>(one);
    matched = matched && expected == static_cast<unsigned>(one);
  }
  return static_cast<std::byte>(node - 256);
}

inline auto repetition(auto &coder, context &state, unsigned position, command target) -> command
{
  auto const current = state.state_;
  auto const wanted = state.index(target.distance_);
  auto const size = target.length_;
  unsigned index = 0;
  if (coder.bit(rep_g0 + current, wanted != 0)) {
    index = 1;
    if (coder.bit(rep_g1 + current, wanted != 1)) {
      index = 2 + static_cast<unsigned>(coder.bit(rep_g2 + current, wanted == 3));
    }
  } else if (!coder.bit(rep_short + (current * 16) + position, size != 1)) {
    state.repeat(true);
    return { .length_ = 1, .distance_ = state.recent_.front() };
  }
  auto const distance = state.recent_.at(index);
  state.promote(index);
  state.repeat(false);
  return { .length_ = length(coder, rep_lengths, position, size), .distance_ = distance };
}

inline auto transfer(auto &coder, model const &state, context &next, command target = {}) -> command
{
  auto const current = next.state_;
  auto const position = state.position_state();
  if (!coder.bit(is_match + (current * 16) + position, target.marker_ || target.distance_ != 0)) {
    auto const value = literal(coder, state, target.literal_);
    next.literal();
    return { .literal_ = value };
  }
  auto const wanted = next.index(target.distance_);
  if (coder.bit(is_rep + current, wanted < 4)) { return repetition(coder, next, position, target); }
  auto const size = length(coder, match_lengths, position, target.length_);
  auto const code = distance_code(coder, size, target);
  if (code == end_distance) { return { .length_ = size, .marker_ = true }; }
  next.recent_.back() = code + 1;
  next.promote(3);
  next.match();
  return { .length_ = size, .distance_ = code + 1 };
}

// NOLINTEND(cppcoreguidelines-avoid-magic-numbers,readability-magic-numbers)
}// namespace dacoexec::detail::lzma
#endif
