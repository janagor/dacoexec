//! DRL1 packet transitions into an already reserved native frame.
#ifndef DACOEXEC_RLE_FRAME_HPP
#define DACOEXEC_RLE_FRAME_HPP
#include <cstddef>
#include <dacoexec/detail/codec/input_frame.hpp>
#include <dacoexec/detail/codec/step.hpp>
#include <dacoexec/detail/rle/packet_reader.hpp>
#include <dacoexec/result.hpp>
#include <span>

namespace dacoexec::detail::rle {
struct packets
{
  packet_reader packet_{};

  [[nodiscard]] static constexpr auto missing_field() noexcept -> field { return field::body; }

  auto expand(codec::input_frame<packets> &current, codec::step_io &pages, std::span<std::byte> scratch) noexcept
    -> result<void>
  {
    if (packet_.pending_ == 0) {
      auto const control = pages.input_.front();
      auto const position = pages.state_.progress_.bit_offset_;
      auto const moved = pages.consume(1);
      if (!moved.has_value()) { return moved; }
      --current.left_;
      auto const parsed = packet_.start(control, current.left_, scratch.size() - current.produced_, position);
      if (!parsed.has_value() || pages.input_.empty()) { return parsed; }
    }
    auto const count = packet_.required(pages.input_.size());
    auto const bytes = pages.input_.first(count);
    auto const moved = pages.consume(count);
    if (!moved.has_value()) { return moved; }
    current.left_ -= count;
    current.produced_ += packet_.expand(bytes, scratch.subspan(current.produced_));
    return result<void>::success();
  }
};

using frame = codec::input_frame<packets>;
}// namespace dacoexec::detail::rle
#endif
