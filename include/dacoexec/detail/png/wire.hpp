#ifndef DACOEXEC_DETAIL_PNG_WIRE_HPP
#define DACOEXEC_DETAIL_PNG_WIRE_HPP
#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <dacoexec/detail/png/raster.hpp>
#include <span>

namespace dacoexec::detail::png {
inline constexpr std::array signature{ std::byte{ 0x89 },
  std::byte{ 'P' },
  std::byte{ 'N' },
  std::byte{ 'G' },
  std::byte{ 13 },
  std::byte{ 10 },
  std::byte{ 26 },
  std::byte{ 10 } };
inline constexpr std::uint32_t ihdr = 0x49484452U;
inline constexpr std::uint32_t idat = 0x49444154U;
inline constexpr std::uint32_t iend = 0x49454E44U;
inline constexpr std::uint32_t plte = 0x504C5445U;
inline constexpr std::uint32_t trns = 0x74524E53U;
inline constexpr std::uint32_t actl = 0x6163544CU;
inline constexpr std::uint32_t fctl = 0x6663544CU;
inline constexpr std::uint32_t fdat = 0x66644154U;
inline constexpr std::size_t type_size = 4;
inline constexpr std::size_t chunk_header = 8;
inline constexpr std::size_t header_data = 13;
inline constexpr std::size_t checksum_size = 4;
inline constexpr std::size_t prefix_size = signature.size() + chunk_header + header_data + checksum_size;
inline constexpr std::size_t depth_position = 8;
inline constexpr std::size_t color_position = 9;
inline constexpr std::size_t compression_position = 10;
inline constexpr std::size_t filter_position = 11;
inline constexpr std::size_t interlace_position = 12;
inline constexpr unsigned gray = 0;
inline constexpr unsigned rgb = 2;
inline constexpr unsigned indexed = 3;
inline constexpr unsigned gray_alpha = 4;
inline constexpr unsigned rgba = 6;
inline constexpr std::size_t rgb_key_size = 6;
}// namespace dacoexec::detail::png
#endif
