//! Incremental DHF1 body. The width table precedes the counted payload.
#ifndef DACOEXEC_HUFFMAN_INPUT_FRAME_HPP
#define DACOEXEC_HUFFMAN_INPUT_FRAME_HPP
#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <dacoexec/detail/codec/frame_decoder.hpp>
#include <dacoexec/detail/codec/input_frame.hpp>
#include <dacoexec/detail/codec/native_fields.hpp>
#include <dacoexec/detail/codec/step.hpp>
#include <dacoexec/detail/huffman/input_table.hpp>
#include <dacoexec/detail/huffman/types.hpp>
#include <dacoexec/result.hpp>
#include <limits>
#include <span>

namespace dacoexec::detail::huffman {
struct packed_body
{
  input_table tree_{};
  code_length_table widths_{};
  std::size_t filled_ = 0;

  [[nodiscard]] auto missing_field() const noexcept -> field
  { return filled_ == widths_.size() ? field::body : field::literal_tree; }

  auto read_table(codec::step_io &pages, std::uint64_t start) noexcept -> result<void>
  {
    auto const count = std::min(pages.input_.size(), widths_.size() - filled_);
    auto const input = pages.input_.first(count);
    auto const moved = pages.consume(count);
    if (!moved.has_value()) { return moved; }
    for (auto value : input) { widths_.at(filled_++) = std::to_integer<std::uint8_t>(value); }
    if (filled_ != widths_.size()) { return result<void>::success(); }
    return tree_.build(widths_, start);
  }

  auto expand(codec::input_frame<packed_body> &current, codec::step_io &pages, std::span<std::byte> scratch) noexcept
    -> result<void>
  {
    if (filled_ != widths_.size()) { return read_table(pages, current.body_start_); }
    auto const value = pages.input_.front();
    auto const moved = pages.consume(1, false);
    if (!moved.has_value()) { return moved; }
    --current.left_;
    auto plain = scratch.subspan(current.produced_);
    auto const expanded = tree_.expand(value, pages.state_.progress_.bit_offset_, plain);
    current.produced_ = scratch.size() - plain.size();
    return expanded;
  }
};

inline constexpr auto signature = codec::native_magic<std::array{ 'D', 'H', 'F', '1' }>;

struct input_limits
{
  std::size_t max_frame_size_ = codec::native_max_frame;
  std::uint64_t max_output_bytes_ = std::numeric_limits<std::uint64_t>::max();
};

using input_frame = codec::input_frame<packed_body>;
using input_decoder = codec::frame_decoder<input_frame, signature, input_limits>;
}// namespace dacoexec::detail::huffman
#endif
