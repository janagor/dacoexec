//! DAH1 bodies use the pre-update FGK path followed by a byte only at NYT.
#ifndef DACOEXEC_ADAPTIVE_HUFFMAN_PAYLOAD_HPP
#define DACOEXEC_ADAPTIVE_HUFFMAN_PAYLOAD_HPP

#include <array>
#include <cstddef>
#include <cstdint>
#include <dacoexec/bit.hpp>
#include <dacoexec/detail/adaptive_huffman/tree.hpp>
#include <dacoexec/error.hpp>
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

[[nodiscard]] inline auto read_symbol(tree const &model, bit_reader &reader) -> std::byte
{
  auto number = tree::root;
  while (!model.at(number).leaf()) {
    if (reader.remaining_bits() == 0) { throw exception(errc::invalid_payload, "Incomplete FGK path"); }
    auto const &branch = model.at(number);
    number = reader.read_bit() ? branch.right_ : branch.left_;
  }
  if (number != model.nyt()) { return static_cast<std::byte>(model.at(number).symbol_); }
  if (number == 0 || reader.remaining_bits() < literal_bits) {
    throw exception(errc::invalid_payload, "Unexpected or incomplete NYT literal");
  }
  auto const value = static_cast<std::byte>(reader.read_bits(literal_bits));
  if (model.find(value) != tree::none) { throw exception(errc::invalid_payload, "Repeated NYT literal"); }
  return value;
}

// The native envelope bounds both sizes by 16 MiB.
[[nodiscard]] inline auto decode_payload(std::span<std::byte const> bytes, std::size_t count) -> std::vector<std::byte>
{
  tree model;
  bit_reader reader(bytes, bytes.size() * literal_bits);
  std::vector<std::byte> plain;
  plain.reserve(count);
  while (plain.size() < count) {
    auto const value = read_symbol(model, reader);
    plain.push_back(value);
    model.observe(value);
  }
  if (reader.remaining_bits() >= literal_bits
      || reader.read_bits(static_cast<unsigned>(reader.remaining_bits())) != 0) {
    throw exception(errc::invalid_payload, "Invalid FGK padding");
  }
  return plain;
}
}// namespace dacoexec::detail::adaptive_huffman
#endif
