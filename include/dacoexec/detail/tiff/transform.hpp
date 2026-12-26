//! Reversible TIFF sample layout, byte order and Predictor 2.
#ifndef DACOEXEC_DETAIL_TIFF_TRANSFORM_HPP
#define DACOEXEC_DETAIL_TIFF_TRANSFORM_HPP
#include <dacoexec/detail/tiff/wire.hpp>

namespace dacoexec::detail::tiff {
inline constexpr unsigned clear_code = 256;
inline constexpr unsigned end_code = 257;
inline constexpr unsigned initial_width = 9;
inline constexpr unsigned max_width = 12;
inline constexpr unsigned pack_limit = 128;

// TIFF raises its width one dictionary entry before GIF.
inline void grow(unsigned &width, unsigned next) noexcept
{
  if (width < max_width && next + 1 == (1U << width)) { ++width; }
}

inline auto get(bytes row, std::size_t sample, unsigned depth, wire order) noexcept -> unsigned
{
  if (depth == octet) { return std::to_integer<unsigned>(row.subspan(sample).front()); }
  if (depth > octet) { return order.read<std::uint16_t>(row.subspan(sample * 2)); }
  auto const per = octet / depth;
  auto const byte = std::to_integer<unsigned>(row.subspan(sample / per).front());
  return (byte >> ((per - 1 - (sample % per)) * depth)) & ((1U << depth) - 1);
}

inline void set(storage row, std::size_t sample, unsigned value, unsigned depth, wire order) noexcept
{
  if (depth == octet) {
    row.subspan(sample).front() = static_cast<std::byte>(value);
    return;
  }
  if (depth > octet) {
    order.put(row.subspan(sample * 2), static_cast<std::uint16_t>(value));
    return;
  }
  auto const per = octet / depth;
  auto &byte = row.subspan(sample / per).front();
  if (sample % per == 0) { byte = std::byte{}; }
  byte |= static_cast<std::byte>(value << ((per - 1 - (sample % per)) * depth));
}

struct transform
{
  std::array<unsigned, 4> previous_{};
  std::size_t sample_{};
  unsigned row_{};

  // One call handles at most a bounded group of samples in a single row.
  template<bool writing>
  auto advance(record const &data, block const &current, bytes source, storage destination) noexcept -> bool
  {
    auto const &spec = data.spec_;
    auto const &geometry = data.shape_;
    auto const &layout = spec.layout_;
    auto const depth = layout.depth_;
    auto const mask = (1U << depth) - 1;
    auto const visible = std::min(geometry.width_, layout.width_ - current.left_);
    auto const valid = row_ < layout.height_ - current.top_;
    auto const components = geometry.components_;
    auto const columns = std::size_t{ geometry.width_ } * components;
    auto const tile_offset = geometry.block_stride_ * row_;
    auto const raster_offset = valid ? geometry.image_.stride_ * (row_ + (writing ? current.top_ : 0U)) : 0U;
    constexpr wire raster{ .order_ = byte_order::big };
    constexpr std::size_t batch = 256;
    auto const end = sample_ + std::min(columns - sample_, batch);
    if (sample_ == 0) { previous_.fill(0); }
    for (; sample_ < end; ++sample_) {
      auto const column = sample_ / components;
      auto const channel = current.plane_ + (sample_ % components);
      bool const in_image = valid && column < visible;
      auto const pixel = ((current.left_ + column) * geometry.channels_) + channel;
      auto const invert = spec.white_zero_ && channel == 0 ? mask : 0U;
      auto &prior = previous_.at(channel);
      if constexpr (writing) {
        auto const sample = in_image ? (get(source.subspan(raster_offset), pixel, depth, raster) ^ invert) : 0U;
        auto const value = spec.predictor_ ? (sample - prior) & mask : sample;
        prior = sample;
        set(destination.subspan(tile_offset), sample_, value, depth, data.wire_);
      } else {
        auto const value = get(source.subspan(tile_offset), sample_, depth, data.wire_);
        prior = spec.predictor_ ? (value + prior) & mask : value;
        if (in_image) { set(destination.subspan(raster_offset), pixel, prior ^ invert, depth, raster); }
      }
    }
    if (sample_ == columns) {
      sample_ = 0;
      ++row_;
    }
    return row_ == current.rows_;
  }
};
}// namespace dacoexec::detail::tiff
#endif
