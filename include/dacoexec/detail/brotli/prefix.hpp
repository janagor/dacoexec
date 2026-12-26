//! RFC 7932 section 3. Prefix descriptions and codewords can cross any page.
#ifndef DACOEXEC_DETAIL_BROTLI_PREFIX_HPP
#define DACOEXEC_DETAIL_BROTLI_PREFIX_HPP
#include <dacoexec/detail/brotli/wire.hpp>
#include <dacoexec/detail/huffman/canonical_impl.hpp>
#include <dacoexec/detail/support/endian.hpp>

namespace dacoexec::detail::brotli {
// NOLINTBEGIN(cppcoreguidelines-avoid-magic-numbers,readability-magic-numbers) Section 3 alphabets and code widths.
inline constexpr unsigned prefix_bits = 15;
inline constexpr unsigned repeat_nonzero = 16;
inline constexpr unsigned repeat_zero = 17;
inline constexpr std::array<unsigned, 18> order{ 1, 2, 3, 4, 0, 5, 17, 6, 16, 7, 8, 9, 10, 11, 12, 13, 14, 15 };

// A singleton (one plus symbol, or zero), 15 counts and the sorted
// symbols. No alignment assumptions about the caller's scratch.
struct table
{
  storage slots_;
  static constexpr unsigned symbols = prefix_bits + 1;
  static constexpr unsigned extent = 2 * (symbols + command_codes);

  [[nodiscard]] auto cell(std::size_t index) const noexcept -> std::span<std::byte, 2>
  { return slots_.subspan(2 * index).first<2>(); }

  [[nodiscard]] auto get(std::size_t index) const noexcept -> unsigned { return support::read_u16_le(cell(index)); }

  static void set(std::span<std::byte, 2> destination, unsigned value) noexcept
  {
    auto const encoded = support::write_u16_le(static_cast<std::uint16_t>(value));
    std::ranges::copy(encoded, destination.begin());
  }

  [[nodiscard]] auto build(std::span<std::uint8_t const> widths) const noexcept -> bool
  {
    huffman::canonical_length_counts counts;
    unsigned single{};
    for (unsigned i = 0; i < widths.size(); ++i) {
      auto const width = widths.subspan(i).front();
      if (width != 0) {
        ++counts.counts_.at(width);
        ++counts.present_;
        single = i + 1;
      }
    }
    if (counts.present_ == 1) {
      set(cell(0), single);
      return true;
    }
    if (!huffman::valid_lengths(counts)) { return false; }
    set(cell(0), 0);
    std::array<unsigned, symbols> next{};
    unsigned start = symbols;
    for (unsigned i = 1; i <= prefix_bits; ++i) {
      next.at(i) = start;
      set(cell(i), counts.counts_.at(i));
      start += counts.counts_.at(i);
    }
    for (unsigned i = 0; i < widths.size(); ++i) {
      auto const width = widths.subspan(i).front();
      if (width != 0) { set(cell(next.at(width)++), i); }
    }
    return true;
  }
};

struct cursor
{
  unsigned code_{};
  unsigned first_{};
  unsigned offset_ = table::symbols;
  unsigned width_ = 1;

  auto read(input &source, table tree, unsigned &symbol, field item) noexcept -> bool
  {
    auto const single = tree.get(0);
    if (single != 0) {
      symbol = single - 1;
      return true;
    }
    // A validated complete code must reach a leaf by depth 15.
    for (;;) {
      unsigned bit{};
      if (!source.read(1, bit, item)) { return false; }
      code_ = (code_ << 1U) | bit;
      auto const count = tree.get(width_++);
      if (code_ - first_ < count) {
        symbol = tree.get(offset_ + (code_ - first_));
        *this = {};
        return true;
      }
      offset_ += count;
      first_ = (first_ + count) << 1U;
    }
  }
};

class prefix_reader
{
  enum class stage : std::uint8_t { skip, small, symbol, shape, meta, third, fourth, length, repeat, done };
  stage next_ = stage::skip;
  unsigned alphabet_{};
  std::array<std::uint8_t, command_codes> widths_{};
  unsigned count_{};
  unsigned index_{};
  unsigned space_ = 32;
  unsigned previous_ = octet;
  unsigned run_{};
  unsigned repeated_{};
  unsigned value_{};
  cursor cursor_{};
  std::array<unsigned, 4> simple_{};
  std::array<std::byte, 2 * (table::symbols + order.size())> meta_{};

  void finish(input &source, table target) noexcept
  {
    if (!target.build(std::span(widths_).first(alphabet_))) {
      source.fail(field::code_length, std::nullopt);
      return;
    }
    next_ = stage::done;
  }

  void small(input &source, table target) noexcept
  {
    unsigned code{};
    auto const position = source.position();
    if (!source.read(static_cast<unsigned>(std::bit_width(alphabet_ - 1)), code, field::alphabet)) { return; }
    if (code >= alphabet_ || widths_.at(code) != 0) {
      source.fail(field::alphabet, position);
      return;
    }
    simple_.at(index_++) = code;
    widths_.at(code) = 1;
    if (index_ != count_) { return; }
    if (count_ == 4) {
      next_ = stage::shape;
      return;
    }
    if (count_ == 3) {
      widths_.at(simple_.at(1)) = 2;
      widths_.at(simple_.at(2)) = 2;
    }
    finish(source, target);
  }

  void shape(input &source, table target) noexcept
  {
    unsigned uneven{};
    if (!source.read(1, uneven, field::code_length)) { return; }
    widths_.at(simple_.at(0)) = static_cast<std::uint8_t>(2 - uneven);
    widths_.at(simple_.at(1)) = 2;
    widths_.at(simple_.at(2)) = static_cast<std::uint8_t>(2 + uneven);
    widths_.at(simple_.at(3)) = static_cast<std::uint8_t>(2 + uneven);
    finish(source, target);
  }

  void meta(input &source, unsigned width) noexcept
  {
    auto const used = width == 0 ? 0U : 32U >> width;
    if (used > space_) {
      source.fail(field::width_tree, std::nullopt);
      return;
    }
    widths_.at(order.at(index_++)) = static_cast<std::uint8_t>(width);
    space_ -= used;
    next_ = stage::meta;
    if (space_ != 0 && index_ != order.size()) { return; }
    auto const lengths = std::span(widths_).first(order.size());
    if (!table{ meta_ }.build(lengths)) {
      source.fail(field::width_tree, std::nullopt);
      return;
    }
    std::ranges::fill(lengths, 0);
    space_ = 1U << prefix_bits;
    index_ = 0;
    next_ = stage::length;
  }

  void add(input &source, table target, unsigned width, unsigned count) noexcept
  {
    auto const used = width == 0 ? 0U : count * ((1U << prefix_bits) >> width);
    if (count > alphabet_ - index_ || used > space_) {
      source.fail(field::width_repeat, std::nullopt);
      return;
    }
    if (width != 0) { previous_ = width; }
    std::ranges::fill(std::span(widths_).subspan(index_, count), static_cast<std::uint8_t>(width));
    index_ += count;
    space_ -= used;
    next_ = stage::length;
    if (space_ == 0) {
      finish(source, target);
    } else if (index_ == alphabet_) {
      source.fail(field::code_length, std::nullopt);
    }
  }

  void repeat(input &source, table target) noexcept
  {
    unsigned extra{};
    auto const bits = value_ == repeat_zero ? 3U : 2U;
    if (!source.read(bits, extra, field::width_repeat)) { return; }
    auto const before = value_ == repeated_ ? run_ : 0;
    repeated_ = value_;
    run_ = 3 + extra;
    if (before != 0) { run_ += (before - 2) << bits; }
    add(source, target, value_ == repeat_zero ? 0 : previous_, run_ - before);
  }

  void read_meta(input &source) noexcept
  {
    unsigned value{};
    if (!source.read(next_ == stage::meta ? 2 : 1, value, field::width_tree)) { return; }
    if (next_ == stage::meta) {
      if (value == 3) {
        next_ = stage::third;
        return;
      }
      constexpr std::array<unsigned, 3> lookup{ 0, 4, 3 };
      meta(source, lookup.at(value));
    } else if (next_ == stage::third) {
      if (value != 0) {
        next_ = stage::fourth;
        return;
      }
      meta(source, 2);
    } else {
      meta(source, value == 0 ? 1 : 5);
    }
  }

public:
  void reset(unsigned alphabet) noexcept
  {
    *this = {};
    alphabet_ = alphabet;
  }

  auto advance(input &source, table target) noexcept -> bool
  {
    unsigned value{};
    switch (next_) {
    case stage::skip:
      if (source.read(2, value, field::width_tree)) {
        next_ = value == 1 ? stage::small : stage::meta;
        index_ = value == 1 ? 0 : value;
      }
      break;
    case stage::small:
      if (source.read(2, value, field::alphabet)) {
        count_ = value + 1;
        next_ = stage::symbol;
      }
      break;
    case stage::symbol:
      small(source, target);
      break;
    case stage::shape:
      shape(source, target);
      break;
    case stage::meta:
    case stage::third:
    case stage::fourth:
      read_meta(source);
      break;
    case stage::length:
      if (cursor_.read(source, table{ meta_ }, value_, field::code_length)) {
        if (value_ >= repeat_nonzero) {
          next_ = stage::repeat;
        } else {
          run_ = 0;
          add(source, target, value_, 1);
        }
      }
      break;
    case stage::repeat:
      repeat(source, target);
      break;
    case stage::done:
      break;
    }
    return next_ == stage::done;
  }
};

// NOLINTEND(cppcoreguidelines-avoid-magic-numbers,readability-magic-numbers)
}// namespace dacoexec::detail::brotli
#endif
