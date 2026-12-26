//! Reconstruct one post-RLE BWT column. The enclosing stream verifies and publishes it.
#ifndef DACOEXEC_DETAIL_BZIP2_INPUT_BLOCK_HPP
#define DACOEXEC_DETAIL_BZIP2_INPUT_BLOCK_HPP
#include <array>
#include <cstddef>
#include <cstdint>
#include <dacoexec/decoder.hpp>
#include <dacoexec/detail/bzip2/common.hpp>
#include <dacoexec/detail/bzip2/format.hpp>
#include <dacoexec/detail/bzip2/input_bits.hpp>
#include <dacoexec/detail/bzip2/input_map.hpp>
#include <dacoexec/detail/bzip2/input_symbols.hpp>
#include <dacoexec/detail/bzip2/input_table.hpp>
#include <dacoexec/detail/codec/step.hpp>
#include <dacoexec/result.hpp>
#include <span>

namespace dacoexec::detail::bzip2 {
class input_block
{
  using outcome = codec::step_result;
  enum class stage : std::uint8_t { randomized, primary, map, tables, codes, complete };
  stage next_ = stage::randomized;
  std::uint32_t primary_ = 0;
  std::uint64_t row_bit_ = 0;
  std::uint64_t body_bit_ = 0;
  input_map fields_;
  alphabet map_;
  std::span<std::byte> selectors_;
  std::span<std::byte> column_;
  std::array<input_table, max_tables> tables_{};
  table_reader lengths_;
  unsigned built_ = 0;
  std::size_t consumed_ = 0;
  code_reader code_;
  input_symbols symbols_;

  [[nodiscard]] auto wanted() const noexcept -> request
  {
    switch (next_) {
    case stage::randomized:
      return { .width_ = 1, .operation_ = field::randomized };
    case stage::primary:
      return { .width_ = primary_bits, .operation_ = field::primary_row };
    case stage::map:
      return fields_.wanted();
    case stage::tables:
      return lengths_.wanted();
    case stage::codes:
      return { .width_ = 1, .operation_ = field::body };
    case stage::complete:
      return {};
    }
    return {};
  }

  auto accept_symbol(input_bits const &bits) noexcept -> result<void>
  {
    auto const group = consumed_ / group_size;
    auto const choice = std::to_integer<unsigned>(selectors_.subspan(group).front());
    auto const decoded = code_.accept(bits, tables_.at(choice));
    if (auto const *error = decoded.error_if()) { return result<void>::fail(*error); }
    auto const symbol = *decoded.value_if();
    if (symbol == max_symbols) { return result<void>::success(); }
    ++consumed_;
    auto const invalid_count =
      result<void>::fail({ errc::invalid_payload, field::selector_count, fields_.count_start() });
    if (symbol == map_.eob()) {
      if (group + 1 != fields_.selectors()) { return invalid_count; }
      if (primary_ >= symbols_.count()) {
        return result<void>::fail({ errc::invalid_payload, field::primary_row, row_bit_ });
      }
      next_ = stage::complete;
      return result<void>::success();
    }
    auto const status = symbols_.accept(symbol, map_, column_, code_.start_);
    if (!status.has_value()) { return status; }
    // A selector must remain for the EOB symbol.
    if (consumed_ == fields_.selectors() * group_size) { return invalid_count; }
    return result<void>::success();
  }

public:
  void begin(std::span<std::byte> scratch, std::size_t capacity) noexcept
  {
    column_ = scratch.first(capacity);
    selectors_ = scratch.subspan(capacity, (capacity / group_size) + 1);
    next_ = stage::randomized;
    fields_ = {};
    symbols_ = {};
    built_ = 0;
    consumed_ = 0;
    // Every referenced table is rebuilt, and each code ends on a symbol.
  }

  [[nodiscard]] auto complete() const noexcept -> bool { return next_ == stage::complete; }

  [[nodiscard]] auto primary() const noexcept -> std::uint32_t { return primary_; }

  [[nodiscard]] auto body_bit() const noexcept -> std::uint64_t { return body_bit_; }

  [[nodiscard]] auto column() const noexcept -> std::span<std::byte const> { return column_.first(symbols_.count()); }

  auto advance(input_bits &bits, codec::step_io &pages) noexcept -> outcome
  {
    if (symbols_.pending()) {
      symbols_.expand(column_);
      return outcome::success(step_status::yielded);
    }
    auto const moved = bits.take(pages, wanted());
    if (!moved.has_value() || *moved.value_if() != step_status::yielded) { return moved; }
    switch (next_) {
    case stage::randomized:
      if (bits.value() != 0) { return outcome::fail({ errc::unsupported_coder, field::randomized, bits.start() }); }
      next_ = stage::primary;
      break;
    case stage::primary:
      row_bit_ = bits.start();
      primary_ = static_cast<std::uint32_t>(bits.value());
      if (primary_ >= column_.size()) { return outcome::fail({ errc::invalid_payload, field::primary_row, row_bit_ }); }
      next_ = stage::map;
      break;
    case stage::map: {
      auto const status = fields_.accept(bits, selectors_);
      if (auto const *error = status.error_if()) { return outcome::fail(*error); }
      if (*status.value_if()) {
        map_ = fields_.symbols();
        next_ = stage::tables;
      }
      break;
    }
    case stage::tables: {
      auto const status = lengths_.accept(bits, map_.eob() + 1, tables_.at(built_));
      if (auto const *error = status.error_if()) { return outcome::fail(*error); }
      if (*status.value_if() && ++built_ == fields_.tables()) {
        body_bit_ = pages.state_.progress_.bit_offset_;
        next_ = stage::codes;
      }
      break;
    }
    case stage::codes: {
      auto const status = accept_symbol(bits);
      if (auto const *error = status.error_if()) { return outcome::fail(*error); }
      break;
    }
    case stage::complete:
      return outcome::fail({ errc::invalid_state, field::session });
    }
    return moved;
  }
};
}// namespace dacoexec::detail::bzip2
#endif
