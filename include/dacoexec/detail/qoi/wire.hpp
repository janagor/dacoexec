#ifndef DACOEXEC_DETAIL_QOI_WIRE_HPP
#define DACOEXEC_DETAIL_QOI_WIRE_HPP
#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <dacoexec/detail/support/big_endian.hpp>
#include <dacoexec/image.hpp>// IWYU pragma: export
#include <limits>
#include <span>

namespace dacoexec::qoi {
enum class colorspace : std::uint8_t { srgb, linear };
enum class output : std::uint8_t { source, rgb, rgba };

struct limits
{
  image::limits image_{};
  std::uint64_t max_input_bytes_ = std::numeric_limits<std::uint64_t>::max();
  std::uint64_t max_output_bytes_ = std::numeric_limits<std::uint64_t>::max();
};

struct header
{
  image::layout layout_{};
  image::order source_order_ = image::order::rgb;
  colorspace colorspace_{};
  std::size_t pixel_bytes_{};
};

inline constexpr std::size_t header_bytes = 14;
}// namespace dacoexec::qoi

namespace dacoexec::detail::qoi {
using bytes = std::span<std::byte const>;
using page = std::span<std::byte>;
using pixel = image::rgba8;
inline constexpr std::array magic{ std::byte{ 'q' }, std::byte{ 'o' }, std::byte{ 'i' }, std::byte{ 'f' } };
inline constexpr std::array<std::byte, 8>
  marker{ std::byte{}, std::byte{}, std::byte{}, std::byte{}, std::byte{}, std::byte{}, std::byte{}, std::byte{ 1 } };
inline constexpr auto octet = support::bits_per_byte;
inline constexpr std::size_t width_position = 4;
inline constexpr std::size_t height_position = 8;
inline constexpr std::size_t channels_position = 12;
inline constexpr std::size_t space_position = 13;
inline constexpr unsigned rgb = 0xFE;
inline constexpr unsigned rgba = 0xFF;
inline constexpr unsigned diff = 0x40;
inline constexpr unsigned luma = 0x80;
inline constexpr unsigned run = 0xC0;
inline constexpr unsigned max_run = rgb - run;
inline constexpr unsigned index_size = 64;
inline constexpr unsigned luma_bias = 32;
inline constexpr unsigned diff_bias = 2;
inline constexpr unsigned relative_bias = 8;
inline constexpr unsigned nibble = 4;
inline constexpr unsigned nibble_mask = 15;
inline constexpr unsigned diff_mask = 3;
using table = std::array<pixel, index_size>;

constexpr auto slot(pixel color) noexcept -> std::size_t
{
  constexpr unsigned blue_weight = 7;
  constexpr unsigned green_weight = 5;
  constexpr unsigned alpha_weight = 11;
  return ((color.red_ * 3U) + (color.green_ * green_weight) + (color.blue_ * blue_weight)
           + (color.alpha_ * alpha_weight))
         % index_size;
}

constexpr auto components(pixel color) noexcept -> std::array<std::byte, 4>
{
  return { static_cast<std::byte>(color.red_),
    static_cast<std::byte>(color.green_),
    static_cast<std::byte>(color.blue_),
    static_cast<std::byte>(color.alpha_) };
}

constexpr auto read_color(bytes samples, std::uint8_t alpha) noexcept -> pixel
{
  return { .red_ = std::to_integer<std::uint8_t>(samples.front()),
    .green_ = std::to_integer<std::uint8_t>(samples.subspan(1).front()),
    .blue_ = std::to_integer<std::uint8_t>(samples.subspan(2).front()),
    .alpha_ = samples.size() == 4 ? std::to_integer<std::uint8_t>(samples.back()) : alpha };
}

constexpr auto size(unsigned tag) noexcept -> std::size_t
{
  if (tag == rgba) { return 1 + image::channels(image::order::rgba); }
  if (tag == rgb) { return 1 + image::channels(image::order::rgb); }
  return tag >= luma && tag < run ? 2 : 1;
}
}// namespace dacoexec::detail::qoi
#endif
