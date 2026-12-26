//! DAH1 bodies use the pre-update FGK path followed by a byte only at NYT.
#ifndef DACOEXEC_ADAPTIVE_HUFFMAN_PAYLOAD_HPP
#define DACOEXEC_ADAPTIVE_HUFFMAN_PAYLOAD_HPP

#include <array>
#include <cstddef>
#include <cstdint>
#include <dacoexec/bit.hpp>
#include <dacoexec/detail/adaptive_huffman/tree.hpp>
#include <iterator>
#include <span>
#include <vector>

namespace dacoexec::detail::adaptive_huffman {
inline constexpr unsigned literal_bits = 8;

inline auto write_symbol(tree &model, std::byte value, auto &writer) -> void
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
  while (start != path.size()) { writer.write_bit(path.at(start++)); }
  if (unseen) { writer.write_bits({ .value_ = std::to_integer<std::uint32_t>(value), .bit_count_ = literal_bits }); }
  model.observe(value);
}

// Once N whole bytes have been emitted even a tie selects RAW. Allow one
// worst-case path plus literal to finish before checking this bound.
[[nodiscard]] inline auto encode_payload(std::span<std::byte const> input) -> std::vector<std::byte>
{
  tree model;
  std::vector<std::byte> bytes;
  bytes.reserve(input.size() + (tree::alphabet / literal_bits) + 1);
  bit_writer writer(std::back_inserter(bytes));
  for (auto value : input) {
    write_symbol(model, value, writer);
    if (bytes.size() >= input.size()) { return {}; }
  }
  static_cast<void>(writer.finish());
  return bytes;
}

}// namespace dacoexec::detail::adaptive_huffman
#endif
