//! Composite into caller-owned RGBA storage. Backup and restore only the active rectangle.
#ifndef DACOEXEC_DETAIL_GIF_CANVAS_HPP
#define DACOEXEC_DETAIL_GIF_CANVAS_HPP
#include <dacoexec/detail/codec/step.hpp>
#include <dacoexec/detail/gif/wire.hpp>

namespace dacoexec::detail::gif {
using color = std::array<std::byte, channels>;
using palette = std::array<color, palette_capacity>;
enum class operation : std::uint8_t { initialize, backup, dispose };

class canvas
{
  std::span<std::byte> pixels_;
  std::span<std::byte> saved_;
  std::size_t width_{};
  std::size_t cursor_{};
  color background_{};
  rows rows_;
  std::size_t column_{};
  std::size_t remaining_{};

  [[nodiscard]] auto pixel(std::size_t row, std::size_t column) const noexcept -> std::size_t
  { return ((row * width_) + column) * channels; }

public:
  void reset(std::span<std::byte> storage, std::span<std::byte> previous) noexcept
  {
    pixels_ = storage;
    saved_ = previous;
    cursor_ = 0;
  }

  auto start(info const &screen) noexcept -> result<void>
  {
    if (pixels_.size() < screen.canvas_bytes_) {
      return result<void>::fail({ errc::capacity_exceeded, field::workspace });
    }
    pixels_ = pixels_.first(screen.canvas_bytes_);
    width_ = screen.width_;
    return result<void>::success();
  }

  auto begin(frame_info const &frame, color background, std::size_t workspace) noexcept -> result<void>
  {
    rows_ = {};
    column_ = 0;
    remaining_ = std::size_t{ frame.width_ } * frame.height_;
    cursor_ = 0;
    background_ = frame.control_.transparent_ ? color{} : background;
    if (frame.control_.disposal_ == disposal::previous
        && remaining_ * channels > std::min(saved_.size(), workspace - pixels_.size())) {
      return result<void>::fail({ errc::capacity_exceeded, field::workspace });
    }
    return result<void>::success();
  }

  auto transform(operation action, frame_info const &frame) noexcept -> bool
  {
    bool const initialize = action == operation::initialize;
    auto const width = initialize ? width_ : frame.width_;
    auto const height = initialize ? pixels_.size() / channels / width_ : frame.height_;
    auto const row = cursor_ / width;
    auto const column = cursor_ % width;
    auto const count = std::min(width - column, codec::step_slice / channels);
    auto const offset = initialize ? cursor_ * channels : pixel(row + frame.top_, column + frame.left_);
    auto area = pixels_.subspan(offset, count * channels);
    if (!initialize && frame.control_.disposal_ == disposal::previous) {
      auto const previous = saved_.subspan(cursor_ * channels, area.size());
      if (action == operation::backup) {
        std::ranges::copy(area, previous.begin());
      } else {
        std::ranges::copy(previous, area.begin());
      }
    } else {
      while (!area.empty()) {
        std::ranges::copy(background_, area.begin());
        area = area.subspan(channels);
      }
    }
    cursor_ += count;
    if (cursor_ != width * height) { return false; }
    cursor_ = 0;
    return true;
  }

  auto draw(bytes indices, palette const &colors, frame_info const &frame, std::uint64_t position) noexcept
    -> result<void>
  {
    if (indices.size() > remaining_) {
      return result<void>::fail({ errc::invalid_payload, field::match_length, position });
    }
    for (auto const value : indices) {
      auto const index = std::to_integer<std::uint8_t>(value);
      if (index >= frame.palette_size_) {
        return result<void>::fail({ errc::invalid_payload, field::dictionary, position });
      }
      if (frame.control_.transparent_ != index) {
        auto const offset = pixel(rows_.row_ + frame.top_, column_ + frame.left_);
        std::ranges::copy(colors.at(index), pixels_.subspan(offset).begin());
      }
      if (++column_ == frame.width_) {
        column_ = 0;
        rows_.advance(frame.height_, frame.interlaced_);
      }
    }
    remaining_ -= indices.size();
    return result<void>::success();
  }

  [[nodiscard]] auto complete() const noexcept -> bool { return remaining_ == 0; }

  [[nodiscard]] auto pixels() const noexcept -> bytes { return pixels_; }
};
}// namespace dacoexec::detail::gif
#endif
