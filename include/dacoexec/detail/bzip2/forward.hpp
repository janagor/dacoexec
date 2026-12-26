//! Forward BWT permutation, followed by BZh's first-stage run records.
#ifndef DACOEXEC_DETAIL_BZIP2_FORWARD_HPP
#define DACOEXEC_DETAIL_BZIP2_FORWARD_HPP
#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <dacoexec/detail/bwt/inverse.hpp>
#include <dacoexec/detail/bzip2/common.hpp>
#include <dacoexec/detail/codec/step.hpp>
#include <dacoexec/detail/support/endian.hpp>
#include <dacoexec/result.hpp>
#include <span>

namespace dacoexec::detail::bzip2 {
struct run
{
  std::byte value_;
  std::size_t count_;
};

class forward_walk
{
  static constexpr auto width = sizeof(std::uint32_t);
  std::array<std::uint32_t, byte_values> starts_{};
  std::span<std::byte const> column_;
  std::span<std::byte> entries_;
  std::size_t index_ = 0;
  bool placing_ = false;
  std::size_t left_ = 0;
  std::uint32_t row_ = 0;

  // Advance first. Malformed cycles that do not divide the column
  // length can give different plaintext on the backward DBR1 walk.
  [[nodiscard]] auto read(std::uint32_t &row) const noexcept -> std::byte
  {
    row = support::read_u32_le(entries_.subspan(row * width).first<width>());
    return column_.subspan(row).front();
  }

public:
  void begin(std::span<std::byte const> column, std::span<std::byte> entries) noexcept
  {
    *this = {};
    column_ = column;
    entries_ = entries.first(column.size() * width);
  }

  // Count occurrences, then place indices in stable order. Never require
  // alignment or a zero-filled caller workspace.
  [[nodiscard]] auto prepare() noexcept -> bool
  {
    auto const end = std::min(column_.size(), index_ + codec::step_slice);
    for (; index_ < end; ++index_) {
      auto &bucket = starts_.at(std::to_integer<unsigned>(column_.subspan(index_).front()));
      if (placing_) {
        auto const entry = entries_.subspan(bucket * width).first<width>();
        std::ranges::copy(support::write_u32_le(static_cast<std::uint32_t>(index_)), entry.begin());
      }
      ++bucket;
    }
    if (end != column_.size()) { return false; }
    if (placing_) { return true; }
    bwt::cumulative_starts(starts_);
    placing_ = true;
    index_ = 0;
    return false;
  }

  void rewind(std::uint32_t primary) noexcept
  {
    row_ = primary;
    left_ = column_.size();
  }

  [[nodiscard]] auto empty() const noexcept -> bool { return left_ == 0; }

  // At most five BWT steps. A single record expands to at most 259 bytes.
  [[nodiscard]] auto next(std::uint64_t body_start) noexcept -> result<run>
  {
    auto const value = read(row_);
    --left_;
    std::size_t count = 1;
    while (count < run_prefix && left_ != 0) {
      auto lookahead = row_;
      if (read(lookahead) != value) { break; }
      row_ = lookahead;
      --left_;
      ++count;
    }
    if (count == run_prefix) {
      if (left_ == 0) { return result<run>::fail({ errc::invalid_payload, field::body, body_start }); }
      count += std::to_integer<unsigned>(read(row_));
      --left_;
    }
    return result<run>::success({ .value_ = value, .count_ = count });
  }
};
}// namespace dacoexec::detail::bzip2
#endif
