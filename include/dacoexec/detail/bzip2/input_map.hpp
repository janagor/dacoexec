//! BZh byte groups and MTF-coded table selectors.
#ifndef DACOEXEC_DETAIL_BZIP2_INPUT_MAP_HPP
#define DACOEXEC_DETAIL_BZIP2_INPUT_MAP_HPP
#include <cstddef>
#include <cstdint>
#include <dacoexec/detail/bzip2/common.hpp>
#include <dacoexec/detail/bzip2/format.hpp>
#include <dacoexec/detail/bzip2/input_bits.hpp>
#include <dacoexec/detail/mtf/list.hpp>
#include <dacoexec/result.hpp>
#include <span>

namespace dacoexec::detail::bzip2 {
class input_map
{
  enum class stage : std::uint8_t { groups, mask, tables, count, unary };
  stage next_ = stage::groups;
  byte_map used_;
  unsigned groups_ = 0;
  unsigned group_ = 0;
  unsigned tables_ = 0;
  std::size_t count_ = 0;
  std::size_t used_selectors_ = 0;
  mtf::list order_;
  unsigned rank_ = 0;
  std::uint64_t rank_start_ = 0;
  std::uint64_t count_start_ = 0;

  [[nodiscard]] static auto present(unsigned mask, unsigned index) noexcept -> bool
  { return (mask & (1U << (map_width - 1 - index))) != 0; }

  void record_mask(unsigned value) noexcept
  {
    if (next_ == stage::groups) {
      groups_ = value;
    } else {
      for (unsigned index = 0; index < map_width; ++index) {
        if (present(value, index)) { used_.set((group_ * map_width) + index); }
      }
      ++group_;
    }
    while (group_ < map_width && !present(groups_, group_)) { ++group_; }
    next_ = group_ == map_width ? stage::tables : stage::mask;
  }

public:
  [[nodiscard]] auto wanted() const noexcept -> request
  {
    switch (next_) {
    case stage::groups:
    case stage::mask:
      return { .width_ = map_width, .operation_ = field::alphabet };
    case stage::tables:
      return { .width_ = table_bits, .operation_ = field::table_count };
    case stage::count:
      return { .width_ = selector_bits, .operation_ = field::selector_count };
    case stage::unary:
      return { .width_ = 1, .operation_ = field::selector };
    }
    return {};
  }

  [[nodiscard]] auto symbols() const noexcept -> alphabet { return alphabet(used_); }

  [[nodiscard]] auto tables() const noexcept -> unsigned { return tables_; }

  [[nodiscard]] auto selectors() const noexcept -> std::size_t { return count_; }

  [[nodiscard]] auto count_start() const noexcept -> std::uint64_t { return count_start_; }

  auto accept(input_bits const &bits, std::span<std::byte> selectors) noexcept -> result<bool>
  {
    using outcome = result<bool>;
    auto const value = static_cast<unsigned>(bits.value());
    switch (next_) {
    case stage::groups:
    case stage::mask:
      if (value == 0) { return outcome::fail({ errc::invalid_payload, field::alphabet, bits.start() }); }
      record_mask(value);
      break;
    case stage::tables:
      if (value < min_tables || value > max_tables) {
        return outcome::fail({ errc::invalid_payload, field::table_count, bits.start() });
      }
      tables_ = value;
      next_ = stage::count;
      break;
    case stage::count:
      if (value == 0 || value > selectors.size()) {
        return outcome::fail({ errc::invalid_payload, field::selector_count, bits.start() });
      }
      count_ = value;
      count_start_ = bits.start();
      next_ = stage::unary;
      break;
    case stage::unary:
      if (rank_ == 0) { rank_start_ = bits.start(); }
      if (value != 0) {
        if (++rank_ >= tables_) { return outcome::fail({ errc::invalid_payload, field::selector, rank_start_ }); }
      } else {
        selectors.subspan(used_selectors_++).front() = order_.decode(static_cast<std::byte>(rank_));
        rank_ = 0;
        return outcome::success(used_selectors_ == count_);
      }
      break;
    }
    return outcome::success(false);
  }
};
}// namespace dacoexec::detail::bzip2
#endif
