//! Bounded canonical DEFLATE tables shared by encoder and decoder.
#ifndef DACOEXEC_DEFLATE_DECODE_TABLE_HPP
#define DACOEXEC_DEFLATE_DECODE_TABLE_HPP
#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <dacoexec/detail/deflate/input_bits.hpp>
#include <dacoexec/detail/deflate/matches.hpp>
#include <dacoexec/result.hpp>
#include <span>

namespace dacoexec::detail::deflate {
enum class alphabet : std::uint8_t { literal_length, distance, code_length };

struct codeword
{
  unsigned bits_ = 0;
  unsigned width_ = 0;
};

class decode_table
{
  struct interval
  {
    unsigned first_ = 0;
    unsigned count_ = 0;
    unsigned offset_ = 0;
  };

  std::array<interval, max_code_bits + 1> intervals_{};
  std::array<unsigned, literal_count> symbols_{};
  unsigned max_width_ = 0;
  unsigned limit_ = 0;

  constexpr void assign_symbols(std::span<unsigned const> widths, std::span<codeword> words) noexcept
  {
    auto const levels = std::span(intervals_);
    // Within each width, increasing symbols receive consecutive codes.
    std::array<unsigned, max_code_bits + 1> used{};
    unsigned symbol = 0;
    for (auto width : widths) {
      if (width != 0) {
        auto const &level = levels.subspan(width).front();
        auto const index = std::span(used).subspan(width).front()++;
        std::span(symbols_).subspan(level.offset_ + index).front() = symbol;
        if (!words.empty()) { words.subspan(symbol).front() = { .bits_ = level.first_ + index, .width_ = width }; }
      }
      ++symbol;
    }
  }

public:
  [[nodiscard]] constexpr auto accepts(unsigned symbol) const noexcept -> bool { return symbol < limit_; }

  [[nodiscard]] constexpr auto empty() const noexcept -> bool { return max_width_ == 0; }

  constexpr auto build(alphabet kind, std::span<unsigned const> widths, std::span<codeword> words = {}) noexcept
    -> result<void>
  {
    auto const literal = kind == alphabet::literal_length;
    auto const distance = kind == alphabet::distance;
    auto const other_capacity = distance ? distance_count : code_length_count;
    auto const other_limit = distance ? distance_ranges.symbol_limit() : code_length_count;
    auto const capacity = literal ? literal_count : other_capacity;
    limit_ = literal ? length_ranges.symbol_limit() : other_limit;
    constexpr unsigned max_header_width = 7;
    auto const max_bits = kind == alphabet::code_length ? max_header_width : max_code_bits;
    auto const other_field = distance ? field::distance_tree : field::width_tree;
    auto const operation = literal ? field::literal_tree : other_field;
    auto const invalid = result<void>::fail({ errc::invalid_payload, operation });
    if (widths.size() > capacity || (!words.empty() && widths.size() > words.size())) { return invalid; }
    if (literal && (widths.size() <= end_of_block || widths.subspan(end_of_block).front() == 0)) { return invalid; }
    intervals_.fill({});
    max_width_ = 0;
    auto levels = std::span(intervals_);
    for (auto width : widths) {
      if (width > max_bits) { return invalid; }
      if (width != 0) { ++levels.subspan(width).front().count_; }
      max_width_ = std::max(max_width_, width);
    }
    if (max_width_ == 0 && distance) { return result<void>::success(); }
    unsigned next = 0;
    unsigned offset = 0;
    for (unsigned width = 1; width <= max_width_; ++width) {
      next <<= 1U;
      auto &level = levels.subspan(width).front();
      level.first_ = next;
      level.offset_ = offset;
      next += level.count_;
      offset += level.count_;
      if (next > (1U << width)) { return invalid; }
    }
    if (next != (1U << max_width_) && (max_width_ != 1 || kind == alphabet::code_length)) { return invalid; }
    assign_symbols(widths, words);
    return result<void>::success();
  }

  // Huffman bits are transmitted in code order, unlike extra fields.
  constexpr auto extend(codeword &prefix, unsigned bit) const noexcept -> field_result
  {
    auto const invalid = field_result::fail({ errc::invalid_payload, field::input });
    if (prefix.width_ >= max_width_ || bit > 1) { return invalid; }
    prefix.bits_ = (prefix.bits_ << 1U) | bit;
    ++prefix.width_;
    auto const &level = std::span(intervals_).subspan(prefix.width_).front();
    auto const index = prefix.bits_ - level.first_;
    if (index < level.count_) {
      auto const symbol = std::span(symbols_).subspan(level.offset_ + index).front();
      if (!accepts(symbol)) { return invalid; }
      prefix = {};
      return field_result::success(symbol);
    }
    if (prefix.width_ == max_width_) { return invalid; }
    return field_result::success(std::nullopt);
  }
};

inline constexpr auto literal_widths = []() -> std::array<unsigned, literal_count> {
  constexpr unsigned first_long = 144;
  constexpr unsigned last_group = 280;
  constexpr unsigned short_width = 7;
  constexpr unsigned middle_width = 8;
  constexpr unsigned long_width = 9;
  std::array<unsigned, literal_count> widths{};
  widths.fill(middle_width);
  std::ranges::fill(std::span(widths).subspan(first_long, end_of_block - first_long), long_width);
  std::ranges::fill(std::span(widths).subspan(end_of_block, last_group - end_of_block), short_width);
  return widths;
}();
inline constexpr auto distance_widths = []() -> std::array<unsigned, distance_count> {
  constexpr unsigned width = 5;
  std::array<unsigned, distance_count> widths{};
  widths.fill(width);
  return widths;
}();
inline constexpr auto fixed_literal_table = []() -> decode_table {
  decode_table table;
  static_cast<void>(table.build(alphabet::literal_length, literal_widths));
  return table;
}();
inline constexpr auto fixed_distance_table = []() -> decode_table {
  decode_table table;
  static_cast<void>(table.build(alphabet::distance, distance_widths));
  return table;
}();
}// namespace dacoexec::detail::deflate
#endif
