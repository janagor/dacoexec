//! DHF1 MSB-first canonical prefix traversal, with one-byte transitions.
#ifndef DACOEXEC_HUFFMAN_INPUT_TABLE_HPP
#define DACOEXEC_HUFFMAN_INPUT_TABLE_HPP

#include <array>
#include <cstddef>
#include <cstdint>
#include <dacoexec/detail/codec/count.hpp>
#include <dacoexec/detail/huffman/canonical_impl.hpp>
#include <dacoexec/detail/huffman/types.hpp>
#include <dacoexec/detail/model/alphabet.hpp>
#include <dacoexec/detail/support/byte.hpp>
#include <dacoexec/result.hpp>
#include <span>

namespace dacoexec::detail::huffman {
class input_table
{
  // At most 255 internal nodes. Zero denotes the root in the cursor and
  // a missing branch in an edge. Values 256..511 store leaves directly.
  using branches = std::array<std::uint16_t, 2>;
  std::array<branches, model::alphabet_size - 1> nodes_{};
  std::uint16_t cursor_ = 0;

public:
  auto build(code_length_table const &widths, std::uint64_t position) noexcept -> result<void>
  {
    canonical_words words{};
    auto const valid = checked_words(widths, words, position);
    if (!valid.has_value()) { return valid; }
    nodes_ = {};
    cursor_ = 0;
    std::uint16_t used = 1;
    for (std::size_t symbol = 0; symbol != words.size(); ++symbol) {
      auto const word = words.at(symbol);
      std::uint16_t node = 0;
      for (unsigned left = word.length_; left != 0; --left) {
        auto const bit = (word.bits_ >> (left - 1U)) & 1U;
        auto &edge = nodes_.at(node).at(bit);
        if (left == 1) {
          edge = static_cast<std::uint16_t>(model::alphabet_size + symbol);
        } else {
          // A complete, already validated tree has one fewer fork than leaves.
          if (edge == 0) { edge = used++; }
          node = edge;
        }
      }
    }
    return result<void>::success();
  }

  // The byte was fetched, but an invalid branch can leave bits uninterpreted.
  // Empty output here means that all declared plaintext was reconstructed.
  auto expand(std::byte value, std::uint64_t &position, std::span<std::byte> &plain) noexcept -> result<void>
  {
    auto end = position;
    auto const advanced = codec::advance_bytes_as_bits(end, 1);
    if (!advanced.has_value()) { return advanced; }
    auto const bits = std::to_integer<unsigned>(value);
    for (unsigned left = support::bits_per_byte; left != 0; --left) {
      if (plain.empty()) {
        auto const start = position;
        position = end;
        auto const mask = (1U << left) - 1U;
        if (left == support::bits_per_byte || (bits & mask) != 0) {
          return result<void>::fail({ errc::invalid_payload, field::padding, start });
        }
        break;
      }
      auto const bit = (bits >> (left - 1U)) & 1U;
      auto const start = position++;
      cursor_ = nodes_.at(cursor_).at(bit);
      if (cursor_ == 0) { return result<void>::fail({ errc::invalid_payload, field::body, start }); }
      if (cursor_ >= model::alphabet_size) {
        plain.front() = static_cast<std::byte>(cursor_ - model::alphabet_size);
        plain = plain.subspan(1);
        cursor_ = 0;
      }
    }
    return result<void>::success();
  }
};
}// namespace dacoexec::detail::huffman
#endif
