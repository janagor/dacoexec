//! Incremental BZh delta-coded widths and canonical Huffman decoding.
#ifndef DACOEXEC_DETAIL_BZIP2_INPUT_TABLE_HPP
#define DACOEXEC_DETAIL_BZIP2_INPUT_TABLE_HPP
#include <array>
#include <cstdint>
#include <dacoexec/detail/bzip2/format.hpp>
#include <dacoexec/detail/bzip2/input_bits.hpp>
#include <dacoexec/result.hpp>
#include <span>

namespace dacoexec::detail::bzip2 {
struct input_table
{
  canonical codes_{};
  std::array<unsigned, max_symbols> symbols_{};

  auto build(std::span<unsigned const> widths) noexcept -> result<void>
  {
    auto const status = codes_.build(widths);
    if (!status.has_value()) { return status; }
    auto cursor = codes_.offset_;
    unsigned symbol = 0;
    for (auto width : widths) { symbols_.at(cursor.at(width)++) = symbol++; }
    return result<void>::success();
  }
};

class table_reader
{
  enum class stage : std::uint8_t { initial, change, direction };
  stage next_ = stage::initial;
  unsigned width_ = 0;
  lengths widths_{};
  unsigned used_ = 0;
  std::uint64_t start_ = 0;
  std::uint64_t delta_ = 0;

public:
  [[nodiscard]] auto wanted() const noexcept -> request
  { return { .width_ = next_ == stage::initial ? length_bits : 1U, .operation_ = field::code_length }; }

  auto accept(input_bits const &bits, unsigned count, input_table &table) noexcept -> result<bool>
  {
    using outcome = result<bool>;
    if (next_ == stage::change) {
      if (bits.value() != 0) {
        next_ = stage::direction;
        delta_ = bits.start();
      } else {
        widths_.at(used_++) = width_;
        if (used_ == count) {
          if (!table.build(std::span(widths_).first(count)).has_value()) {
            return outcome::fail({ errc::invalid_payload, field::code_length, start_ });
          }
          *this = {};
          return outcome::success(true);
        }
      }
      return outcome::success(false);
    }
    if (next_ == stage::initial) {
      start_ = bits.start();
      delta_ = start_;
      width_ = static_cast<unsigned>(bits.value());
    } else if (bits.value() != 0) {
      --width_;
    } else {
      ++width_;
    }
    if (width_ == 0 || width_ > max_length) {
      return outcome::fail({ errc::invalid_payload, field::code_length, delta_ });
    }
    next_ = stage::change;
    return outcome::success(false);
  }
};

struct code_reader
{
  unsigned code_ = 0;
  unsigned width_ = 0;
  std::uint64_t start_ = 0;

  // max_symbols is outside every alphabet and denotes an unfinished code.
  auto accept(input_bits const &bits, input_table const &table) noexcept -> result<unsigned>
  {
    if (width_ == 0) { start_ = bits.start(); }
    code_ = (code_ << 1U) | static_cast<unsigned>(bits.value());
    auto const &codes = table.codes_;
    auto const first = codes.first_.at(++width_);
    if (code_ >= first && code_ - first < codes.count_.at(width_)) {
      auto const symbol = table.symbols_.at(codes.offset_.at(width_) + (code_ - first));
      code_ = 0;
      width_ = 0;
      return result<unsigned>::success(symbol);
    }
    if (width_ == max_length) { return result<unsigned>::fail({ errc::invalid_payload, field::body, start_ }); }
    return result<unsigned>::success(max_symbols);
  }
};
}// namespace dacoexec::detail::bzip2
#endif
