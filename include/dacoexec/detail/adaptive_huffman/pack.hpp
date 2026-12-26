//! Pre-update FGK paths and NYT literals, packed into bounded storage.
#ifndef DACOEXEC_ADAPTIVE_HUFFMAN_PACK_HPP
#define DACOEXEC_ADAPTIVE_HUFFMAN_PACK_HPP
#include <array>
#include <cstddef>
#include <dacoexec/detail/adaptive_huffman/tree.hpp>
#include <dacoexec/detail/codec/native_candidate.hpp>
#include <dacoexec/detail/codec/packed_output.hpp>
#include <dacoexec/detail/support/byte.hpp>
#include <span>

namespace dacoexec::detail::adaptive_huffman {
inline auto pack_symbol(tree &model, std::byte value, codec::packed_output &writer) noexcept -> bool
{
  auto number = model.find(value);
  bool const unseen = number == tree::none;
  if (unseen) { number = model.nyt(); }
  // With 257 leaves a path can have at most 256 edges.
  std::array<bool, tree::alphabet> path{};
  auto start = path.size();
  while (number != tree::root) {
    auto const parent = model.at(number).parent_;
    path.at(--start) = model.at(parent).right_ == number;
    number = parent;
  }
  while (start != path.size()) {
    if (!writer.bit(path.at(start++))) { return false; }
  }
  if (unseen && !writer.field<support::bits_per_byte>(std::to_integer<unsigned>(value))) { return false; }
  model.observe(value);
  return true;
}

inline auto pack(std::span<std::byte const> input, std::span<std::byte> destination) noexcept -> std::size_t
{
  tree model;
  codec::packed_output writer{ .storage_ = destination };
  for (auto value : input) {
    if (!pack_symbol(model, value, writer)) { return 0; }
  }
  return writer.written_;
}

using candidate = codec::native_candidate<pack>;
}// namespace dacoexec::detail::adaptive_huffman
#endif
