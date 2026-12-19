//! Canonical DEFLATE alphabets, RFC 1951 sections 3.2.2, 3.2.6 and 3.2.7.
#ifndef DACOEXEC_DEFLATE_HUFFMAN_HPP
#define DACOEXEC_DEFLATE_HUFFMAN_HPP

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <dacoexec/detail/deflate/bits.hpp>
#include <dacoexec/detail/deflate/codes.hpp>
#include <dacoexec/error.hpp>
#include <span>

namespace dacoexec::detail::deflate {
enum class alphabet : std::uint8_t { literal_length, distance, code_length };

struct codeword
{
  unsigned bits_ = 0;
  unsigned width_ = 0;
};

class huffman_tree
{
public:
  constexpr huffman_tree(alphabet kind, std::span<unsigned const> widths) : kind_(kind)
  {
    constexpr unsigned max_header_width = 7;
    auto const limit = kind == alphabet::code_length ? max_header_width : max_code_bits;
    if (widths.size() > capacity()) { throw exception(errc::invalid_payload, "Oversized DEFLATE alphabet"); }
    for (auto width : widths) {
      if (width > limit) { throw exception(errc::invalid_payload, "Excessive DEFLATE code length"); }
      if (width != 0) { ++counts_.at(width); }
      max_width_ = std::max(width, max_width_);
    }
    if (kind == alphabet::literal_length
        && (widths.size() <= end_of_block || widths.subspan(end_of_block).front() == 0)) {
      throw exception(errc::invalid_payload, "Missing DEFLATE end-of-block code");
    }
    if (max_width_ == 0 && kind == alphabet::distance) { return; }
    build_intervals();
    auto next = first_;
    unsigned symbol = 0;
    for (auto width : widths) {
      if (width != 0) {
        auto const bits = next.at(width)++;
        words_.at(symbol) = { .bits_ = bits, .width_ = width };
        symbols_.at(offsets_.at(width) + (bits - first_.at(width))) = symbol;
      }
      ++symbol;
    }
  }

  [[nodiscard]] constexpr auto code(unsigned symbol) const -> codeword
  {
    check_symbol(symbol);
    auto const word = words_.at(symbol);
    if (word.width_ == 0) { throw exception(errc::invalid_payload, "Absent DEFLATE symbol"); }
    return word;
  }

  template<class R> [[nodiscard]] auto decode(bit_reader<R> &input) const -> unsigned
  {
    unsigned bits = 0;
    for (unsigned width = 1; width <= max_width_; ++width) {
      bits = (bits << 1U) | input.read(1);
      auto const first = first_.at(width);
      if (bits >= first && bits - first < counts_.at(width)) {
        auto const symbol = symbols_.at(offsets_.at(width) + (bits - first));
        check_symbol(symbol);
        return symbol;
      }
    }
    // Includes an absent distance tree and the unused branch of a singleton.
    throw exception(errc::invalid_payload, "Invalid DEFLATE code");
  }

private:
  [[nodiscard]] constexpr auto capacity() const noexcept -> unsigned
  {
    if (kind_ == alphabet::literal_length) { return literal_count; }
    if (kind_ == alphabet::distance) { return distance_count; }
    return code_length_count;
  }

  constexpr void check_symbol(unsigned symbol) const
  {
    if (symbol >= capacity() || (kind_ == alphabet::literal_length && symbol >= lengths.symbol_limit())
        || (kind_ == alphabet::distance && symbol >= distances.symbol_limit())) {
      throw exception(errc::invalid_payload, "Reserved DEFLATE symbol");
    }
  }

  // At each depth, shorter codes occupy the range below first. The next
  // count consecutive codes index one slice of the length-sorted symbols.
  constexpr void build_intervals()
  {
    unsigned next = 0;
    unsigned offset = 0;
    for (unsigned width = 1; width <= max_width_; ++width) {
      next <<= 1U;
      first_.at(width) = next;
      offsets_.at(width) = offset;
      next += counts_.at(width);
      offset += counts_.at(width);
      if (next > (1U << width)) { throw exception(errc::invalid_payload, "Oversubscribed DEFLATE tree"); }
    }
    if (next != (1U << max_width_) && (max_width_ != 1 || kind_ == alphabet::code_length)) {
      throw exception(errc::invalid_payload, "Incomplete DEFLATE tree");
    }
  }

  alphabet kind_;
  unsigned max_width_ = 0;
  std::array<unsigned, max_code_bits + 1> counts_{};
  std::array<unsigned, max_code_bits + 1> first_{};
  std::array<unsigned, max_code_bits + 1> offsets_{};
  std::array<unsigned, literal_count> symbols_{};
  std::array<codeword, literal_count> words_{};
};

// Include all reserved positions in the canonical ordering.
inline constexpr auto fixed_literals = []() -> huffman_tree {
  constexpr unsigned first_long = 144;
  constexpr unsigned last_group = 280;
  constexpr unsigned short_width = 7;
  constexpr unsigned middle_width = 8;
  constexpr unsigned long_width = 9;
  std::array<unsigned, literal_count> widths{};
  widths.fill(middle_width);
  std::ranges::fill(std::span(widths).subspan(first_long, end_of_block - first_long), long_width);
  std::ranges::fill(std::span(widths).subspan(end_of_block, last_group - end_of_block), short_width);
  return { alphabet::literal_length, widths };
}();

inline constexpr auto fixed_distances = []() -> huffman_tree {
  constexpr unsigned width = 5;
  std::array<unsigned, distance_count> widths{};
  widths.fill(width);
  return { alphabet::distance, widths };
}();
}// namespace dacoexec::detail::deflate
#endif// DACOEXEC_DEFLATE_HUFFMAN_HPP
