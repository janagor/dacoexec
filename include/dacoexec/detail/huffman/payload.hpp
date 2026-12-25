//! Reusable candidate. Reject unprofitable tables before packing any bits.
#ifndef DACOEXEC_HUFFMAN_PAYLOAD_HPP
#define DACOEXEC_HUFFMAN_PAYLOAD_HPP
#include <cstddef>
#include <cstdint>
#include <dacoexec/detail/codec/native_fields.hpp>
#include <dacoexec/detail/huffman/canonical_impl.hpp>
#include <dacoexec/detail/huffman/encode_cost.hpp>
#include <dacoexec/detail/huffman/pack.hpp>
#include <dacoexec/detail/huffman/tree.hpp>
#include <dacoexec/detail/huffman/types.hpp>
#include <dacoexec/detail/model/alphabet.hpp>
#include <dacoexec/detail/support/byte.hpp>
#include <dacoexec/errc.hpp>
#include <dacoexec/result.hpp>
#include <span>
#include <vector>

namespace dacoexec::detail::huffman {
struct packed_candidate
{
  code_length_table widths_{};
  std::vector<std::byte> payload_;

  [[nodiscard]] auto metadata() const noexcept -> std::span<std::byte const>
  { return std::as_bytes(std::span(widths_)); }

  auto build(std::span<std::byte const> plain) -> result<codec::native_kind>
  {
    using outcome = result<codec::native_kind>;
    payload_.clear();
    if (plain.empty() || plain.size() > codec::native_max_frame) {
      return outcome::fail({ errc::invalid_argument, field::plain_size });
    }
    // The limit bounds every increment and the sum of all counters.
    model::frequency_table counts{};
    for (auto byte : plain) { ++counts.at(std::to_integer<unsigned char>(byte)); }
    auto const tree = build_code_lengths(counts, widths_);
    if (auto const *error = tree.error_if()) { return outcome::fail(*error); }
    auto const bits = encoded_bit_count(counts, widths_);
    if (!bits) { return outcome::success(codec::native_kind::raw); }
    constexpr auto width = support::bits_per_byte;
    auto const size = (*bits / width) + static_cast<std::uint64_t>(*bits % width != 0);
    if (plain.size() <= model::alphabet_size || size >= plain.size() - model::alphabet_size) {
      return outcome::success(codec::native_kind::raw);
    }
    canonical_words words{};
    if (!checked_words(widths_, words, 0).has_value()) {
      return outcome::fail({ errc::invalid_state, field::literal_tree });
    }
    payload_.resize(static_cast<std::size_t>(size));
    auto const packed = pack_words(plain, words, payload_);
    if (auto const *error = packed.error_if()) { return outcome::fail(*error); }
    return outcome::success(codec::native_kind::compressed);
  }
};
}// namespace dacoexec::detail::huffman
#endif
