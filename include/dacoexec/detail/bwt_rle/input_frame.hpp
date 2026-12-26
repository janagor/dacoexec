//! Checked DBR1 primary row, rank packets and private inverse walk.
#ifndef DACOEXEC_BWT_RLE_INPUT_FRAME_HPP
#define DACOEXEC_BWT_RLE_INPUT_FRAME_HPP
#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <dacoexec/detail/bwt/inverse.hpp>
#include <dacoexec/detail/codec/input_frame.hpp>
#include <dacoexec/detail/codec/native_decoder.hpp>
#include <dacoexec/detail/codec/native_fields.hpp>
#include <dacoexec/detail/codec/step.hpp>
#include <dacoexec/detail/mtf/list.hpp>
#include <dacoexec/detail/rle/packet_reader.hpp>
#include <dacoexec/detail/support/endian.hpp>
#include <dacoexec/result.hpp>
#include <span>

namespace dacoexec::detail::bwt_rle {
struct packed_body
{
  // Preserve member initialization when the frame's optional constructs
  // this payload. Avoid a redundant clear of the MTF list and inverse walk.
  // NOLINTNEXTLINE(hicpp-use-equals-default,modernize-use-equals-default)
  packed_body() noexcept {}

  static constexpr auto width = sizeof(std::uint32_t);
  std::array<std::byte, width> row_{};
  std::size_t filled_ = 0;
  rle::packet_reader packet_{};
  mtf::list symbols_;
  bwt::reverse_walk walk_{};
  std::size_t recorded_ = 0;
  std::size_t remaining_ = 0;

  [[nodiscard]] static constexpr auto extra_size(std::size_t size) noexcept -> std::size_t
  { return (1 + width) * size; }

  [[nodiscard]] auto pending() const noexcept -> bool { return remaining_ != 0; }

  [[nodiscard]] auto missing_field() const noexcept -> field
  { return filled_ < width ? field::primary_row : field::packet; }

  auto read_row(codec::input_frame<packed_body> &frame, codec::step_io &pages, std::size_t size) noexcept
    -> result<void>
  {
    auto const count = std::min({ width - filled_, frame.left_, pages.input_.size() });
    auto const bytes = pages.input_.first(count);
    auto const moved = pages.consume(count);
    if (!moved.has_value()) { return moved; }
    std::ranges::copy(bytes, std::span(row_).subspan(filled_).begin());
    filled_ += count;
    frame.left_ -= count;
    if ((filled_ < width && frame.left_ == 0)
        || (filled_ == width && !bwt::reverse_walk::valid(size, support::read_u32_le(row_)))) {
      return result<void>::fail({ errc::invalid_payload, field::primary_row, frame.body_start_ });
    }
    return result<void>::success();
  }

  auto expand(codec::input_frame<packed_body> &frame,
    codec::step_io &pages,
    std::span<std::byte> plain,
    std::span<std::byte> scratch) noexcept -> result<void>
  {
    if (filled_ < width) { return read_row(frame, pages, plain.size()); }
    auto const column = scratch.first(plain.size());
    auto const entries = scratch.subspan(plain.size());
    if (pending()) {
      auto const count = std::min(remaining_, codec::step_slice);
      remaining_ -= count;
      walk_.restore(column, entries, plain.subspan(remaining_, count));
      frame.produced_ += count;
      return result<void>::success();
    }
    if (packet_.pending_ == 0) {
      auto const control = pages.input_.front();
      auto const position = pages.state_.progress_.bit_offset_;
      auto const moved = pages.consume(1);
      if (!moved.has_value()) { return moved; }
      --frame.left_;
      auto const started = packet_.start(control, frame.left_, column.size() - recorded_, position);
      if (!started.has_value() || pages.input_.empty()) { return started; }
    }
    auto const count = packet_.required(pages.input_.size());
    auto const bytes = pages.input_.first(count);
    auto const moved = pages.consume(count);
    if (!moved.has_value()) { return moved; }
    frame.left_ -= count;
    auto const ranks = column.subspan(recorded_);
    auto const expanded = packet_.expand(bytes, ranks);
    for (auto &rank : ranks.first(expanded)) {
      rank = symbols_.decode(rank);
      walk_.record(rank, entries.subspan(recorded_ * width).first<width>());
      ++recorded_;
    }
    if (frame.left_ == 0 && recorded_ == column.size()) {
      walk_.begin(support::read_u32_le(row_));
      remaining_ = column.size();
    }
    return result<void>::success();
  }
};

inline constexpr auto signature = codec::native_magic<std::array{ 'D', 'B', 'R', '1' }>;
using input_decoder = codec::native_decoder<packed_body, signature>;
}// namespace dacoexec::detail::bwt_rle
#endif
