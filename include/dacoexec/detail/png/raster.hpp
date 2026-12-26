//! PNG scanline geometry, sample movement and reversible predictors.
#ifndef DACOEXEC_DETAIL_PNG_RASTER_HPP
#define DACOEXEC_DETAIL_PNG_RASTER_HPP
#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <dacoexec/detail/support/big_endian.hpp>
#include <dacoexec/image.hpp>
#include <limits>
#include <span>

namespace dacoexec::png {
enum class filter : std::uint8_t { none, sub, up, average, paeth };

struct limits
{
  static constexpr std::uint64_t default_metadata = 64U << 20U;
  static constexpr std::uint64_t default_chunks = 1U << 20U;
  image::limits image_{};
  std::uint64_t max_input_bytes_ = std::numeric_limits<std::uint64_t>::max();
  std::uint64_t max_output_bytes_ = std::numeric_limits<std::uint64_t>::max();
  std::uint64_t max_metadata_bytes_ = default_metadata;
  std::uint64_t max_chunks_ = default_chunks;
  std::size_t max_workspace_bytes_ = std::numeric_limits<std::size_t>::max();
};

struct header
{
  image::layout layout_{};
  std::size_t row_bytes_{};
  std::size_t pixel_bytes_{};
  std::size_t workspace_bytes_{};
  std::uint64_t filtered_bytes_{};
  bool interlaced_{};
};

struct transparent_sample
{
  std::uint16_t red_or_gray_{};
  std::uint16_t green_{};
  std::uint16_t blue_{};
  constexpr auto operator==(transparent_sample const &) const noexcept -> bool = default;
};
}// namespace dacoexec::png

namespace dacoexec::detail::png {
using dacoexec::png::header;
using dacoexec::png::filter;
using bytes = std::span<std::byte const>;
using page = std::span<std::byte>;
inline constexpr auto octet = support::bits_per_byte;
inline constexpr std::size_t palette_capacity = 256;
inline constexpr std::uint32_t maximum = 0x7FFFFFFFU;

struct pass
{
  unsigned start_x_;
  unsigned start_y_;
  unsigned step_x_;
  unsigned step_y_;
};

inline constexpr std::array<pass, 8> passes{ { { .start_x_ = 0, .start_y_ = 0, .step_x_ = 8, .step_y_ = 8 },
  { .start_x_ = 4, .start_y_ = 0, .step_x_ = 8, .step_y_ = 8 },
  { .start_x_ = 0, .start_y_ = 4, .step_x_ = 4, .step_y_ = 8 },
  { .start_x_ = 2, .start_y_ = 0, .step_x_ = 4, .step_y_ = 4 },
  { .start_x_ = 0, .start_y_ = 2, .step_x_ = 2, .step_y_ = 4 },
  { .start_x_ = 1, .start_y_ = 0, .step_x_ = 2, .step_y_ = 2 },
  { .start_x_ = 0, .start_y_ = 1, .step_x_ = 1, .step_y_ = 2 },
  { .start_x_ = 0, .start_y_ = 0, .step_x_ = 1, .step_y_ = 1 } } };
inline constexpr auto single_pass = passes.size() - 1;

struct rows
{
  std::size_t pass_{};
  std::size_t stop_{};
  std::uint32_t row_{};
  std::uint32_t width_{};
  std::uint32_t height_{};
  std::size_t size_{};
  unsigned bits_{};
  unsigned distance_{};

  [[nodiscard]] auto done() const noexcept -> bool { return pass_ == stop_; }

  [[nodiscard]] auto line() const noexcept -> std::uint32_t
  {
    auto const &step = passes.at(pass_);
    return step.start_y_ + (row_ * step.step_y_);
  }

  static auto samples(std::uint32_t extent, unsigned start, unsigned step) noexcept -> std::uint32_t
  { return extent <= start ? 0U : ((extent - 1U - start) / step) + 1; }

  void select(image::layout const &layout) noexcept
  {
    row_ = 0;
    for (; !done(); ++pass_) {
      auto const &step = passes.at(pass_);
      width_ = samples(layout.width_, step.start_x_, step.step_x_);
      height_ = samples(layout.height_, step.start_y_, step.step_y_);
      if ((width_ != 0U) && (height_ != 0U)) {
        size_ = bits_ >= octet ? std::size_t{ width_ } * (bits_ / octet) : 1U + ((width_ - 1U) / (octet / bits_));
        return;
      }
    }
    size_ = 0;
  }

  void reset(header const &info) noexcept
  {
    pass_ = info.interlaced_ ? 0 : single_pass;
    stop_ = info.interlaced_ ? single_pass : passes.size();
    bits_ = image::channels(info.layout_.order_) * info.layout_.depth_;
    distance_ = (bits_ + octet - 1) / octet;
    select(info.layout_);
  }

  void next(image::layout const &layout) noexcept
  {
    if (++row_ == height_) {
      ++pass_;
      select(layout);
    }
  }
};

inline auto describe(image::layout layout, bool interlace, dacoexec::png::limits const &policy) noexcept
  -> result<header>
{
  using outcome = result<header>;
  layout.stride_ = 0;
  if (layout.width_ > maximum || layout.height_ > maximum) {
    return outcome::fail({ errc::invalid_argument, field::plain_size });
  }
  auto const size = image::measure(layout, policy.image_);
  if (auto const *error = size.error_if()) { return outcome::fail(*error); }
  auto const &geometry = *size.value_if();
  auto const extra = interlace ? geometry.extent_ : 0;
  if (geometry.row_bytes_ > (std::numeric_limits<std::size_t>::max() - extra) / 2U
      || (geometry.row_bytes_ * 2U) + extra == std::numeric_limits<std::size_t>::max()) {
    return outcome::fail({ errc::numeric_overflow, field::workspace });
  }
  header info{ .layout_ = layout,
    .row_bytes_ = geometry.row_bytes_,
    .pixel_bytes_ = geometry.extent_,
    .workspace_bytes_ = (2 * geometry.row_bytes_) + extra + 1,
    .interlaced_ = interlace };
  rows scan;
  scan.reset(info);
  while (!scan.done()) {
    auto const row_size = scan.size_ + 1;
    if (scan.height_ > (std::numeric_limits<std::uint64_t>::max() - info.filtered_bytes_) / row_size) {
      return outcome::fail({ errc::numeric_overflow, field::plain_size });
    }
    info.filtered_bytes_ += scan.height_ * std::uint64_t{ row_size };
    ++scan.pass_;
    scan.select(layout);
  }
  return outcome::success(info);
}

inline auto paeth(int left, int above, int corner) noexcept -> int
{
  auto const abs = [](int value) -> int { return value < 0 ? -value : value; };
  auto const first = abs(above - corner);
  auto const second = abs(left - corner);
  auto const last = abs(left + above - (2 * corner));
  if (first <= second && first <= last) { return left; }
  return second <= last ? above : corner;
}

inline auto predictor(filter mode, bytes row, std::size_t pos, bytes previous, unsigned distance) noexcept -> int
{
  auto const left = pos >= distance ? std::to_integer<int>(row.subspan(pos - distance).front()) : 0;
  auto const above = previous.empty() ? 0 : std::to_integer<int>(previous.subspan(pos).front());
  auto const corner =
    previous.empty() || pos < distance ? 0 : std::to_integer<int>(previous.subspan(pos - distance).front());
  switch (mode) {
  case filter::sub:
    return left;
  case filter::up:
    return above;
  case filter::average:
    return (left + above) / 2;
  case filter::paeth:
    return paeth(left, above, corner);
  default:
    return 0;
  }
}

inline auto packed(bytes row, std::size_t pixel, unsigned bits) noexcept -> unsigned
{
  auto const group = octet / bits;
  auto const shift = octet - (bits * (1U + static_cast<unsigned>(pixel % group)));
  return (std::to_integer<unsigned>(row.subspan(pixel / group).front()) >> shift) & ((1U << bits) - 1);
}

inline void move_pixel(bytes input, std::size_t from, page output, std::size_t destination, unsigned bits) noexcept
{
  if (bits >= octet) {
    auto const size = bits / octet;
    std::ranges::copy(input.subspan(from * size, size), output.subspan(destination * size).begin());
    return;
  }
  auto const group = octet / bits;
  auto const shift = octet - (bits * (1U + static_cast<unsigned>(destination % group)));
  auto &value = output.subspan(destination / group).front();
  value = (value & ~static_cast<std::byte>(((1U << bits) - 1) << shift))
          | static_cast<std::byte>(packed(input, from, bits) << shift);
}
}// namespace dacoexec::detail::png
#endif
