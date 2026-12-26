//! Shared byte raster layout. Channels are interleaved, with unassociated alpha.
#ifndef DACOEXEC_IMAGE_HPP
#define DACOEXEC_IMAGE_HPP
#include <cstddef>
#include <cstdint>
#include <dacoexec/detail/support/byte.hpp>
#include <dacoexec/result.hpp>
#include <limits>
#include <span>

namespace dacoexec::image {
enum class order : std::uint8_t { gray, gray_alpha, rgb, rgba, indexed };

struct rgba8
{
  std::uint8_t red_{};
  std::uint8_t green_{};
  std::uint8_t blue_{};
  std::uint8_t alpha_ = std::numeric_limits<std::uint8_t>::max();
  constexpr auto operator==(rgba8 const &) const noexcept -> bool = default;
};

//! Unsigned samples. Sub-byte samples are MSB first. 16-bit samples are big endian.
//! Zero stride denotes packed rows. Input padding after a row is never a channel.
struct layout
{
  std::uint32_t width_{};
  std::uint32_t height_{};
  order order_ = order::rgb;
  std::uint8_t depth_ = detail::support::bits_per_byte;
  std::size_t stride_{};
  constexpr auto operator==(layout const &) const noexcept -> bool = default;
};

struct limits
{
  static constexpr std::uint32_t default_dimension = 1U << 20U;
  static constexpr std::uint64_t default_pixels = 1U << 28U;
  std::uint32_t max_width_ = default_dimension;
  std::uint32_t max_height_ = default_dimension;
  std::uint64_t max_pixels_ = default_pixels;
  std::size_t max_stride_ = std::numeric_limits<std::size_t>::max();
};

struct geometry
{
  std::size_t row_bytes_{};
  std::size_t stride_{};
  std::size_t extent_{};
  unsigned pixel_bits_{};
};

struct view
{
  layout layout_{};
  std::span<std::byte const> pixels_;
  std::span<rgba8 const> palette_;
};

[[nodiscard]] constexpr auto channels(order format) noexcept -> unsigned
{
  switch (format) {
  case order::gray:
  case order::indexed:
    return 1;
  case order::gray_alpha:
    return 2;
  case order::rgb:
    return 3;
  case order::rgba:
    return 4;
  }
  return 0;
}

[[nodiscard]] constexpr auto measure(layout const &raster, limits const &policy = {}) noexcept -> result<geometry>
{
  using measured = result<geometry>;
  constexpr auto octet = detail::support::bits_per_byte;
  auto const depth = raster.depth_;
  auto const count = channels(raster.order_);
  auto const valid_depth = depth == octet || (depth == 2 * octet && raster.order_ != order::indexed)
                           || (count == 1 && (depth == 1 || depth == 2 || depth == 4));
  if (raster.width_ == 0 || raster.height_ == 0 || count == 0 || !valid_depth) {
    return measured::fail({ errc::invalid_argument, field::plain_size });
  }
  auto const pixels = std::uint64_t{ raster.width_ } * raster.height_;
  if (raster.width_ > policy.max_width_ || raster.height_ > policy.max_height_ || pixels > policy.max_pixels_) {
    return measured::fail({ errc::capacity_exceeded, field::plain_size });
  }
  auto const bits = count * depth;
  auto const row = ((std::uint64_t{ raster.width_ } * bits) + octet - 1) / octet;
  constexpr auto maximum = std::numeric_limits<std::size_t>::max();
  if (row > maximum) { return measured::fail({ errc::numeric_overflow, field::plain_size }); }
  auto const width = static_cast<std::size_t>(row);
  auto const stride = (raster.stride_ != 0U) ? raster.stride_ : width;
  if (stride < width) { return measured::fail({ errc::invalid_argument, field::plain_size }); }
  if (stride > policy.max_stride_) { return measured::fail({ errc::capacity_exceeded, field::plain_size }); }
  if ((raster.height_ - 1U) > (maximum - width) / stride) {
    return measured::fail({ errc::numeric_overflow, field::plain_size });
  }
  return measured::success({ .row_bytes_ = width,
    .stride_ = stride,
    .extent_ = ((raster.height_ - 1U) * stride) + width,
    .pixel_bits_ = bits });
}
}// namespace dacoexec::image
#endif
