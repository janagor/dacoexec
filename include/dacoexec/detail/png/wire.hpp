#ifndef DACOEXEC_DETAIL_PNG_WIRE_HPP
#define DACOEXEC_DETAIL_PNG_WIRE_HPP
#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <dacoexec/detail/png/raster.hpp>
#include <dacoexec/detail/support/crc32.hpp>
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

constexpr auto u32(bytes data, std::size_t offset = 0) noexcept -> std::uint32_t
{ return support::read_be<std::uint32_t>(data.subspan(offset).first<4>()); }

inline auto parse_header(bytes data, dacoexec::png::limits const &policy) noexcept -> result<header>
{
  using outcome = result<header>;
  using image::order;
  image::layout layout{ .width_ = u32(data),
    .height_ = u32(data, 4),
    .depth_ = std::to_integer<std::uint8_t>(data.subspan(depth_position).front()) };
  switch (std::to_integer<unsigned>(data.subspan(color_position).front())) {
  case gray:
    layout.order_ = order::gray;
    break;
  case rgb:
    layout.order_ = order::rgb;
    break;
  case indexed:
    layout.order_ = order::indexed;
    break;
  case gray_alpha:
    layout.order_ = order::gray_alpha;
    break;
  case rgba:
    layout.order_ = order::rgba;
    break;
  default:
    return outcome::fail({ errc::invalid_archive, field::method });
  }
  if (data.subspan(compression_position).front() != std::byte{} || data.subspan(filter_position).front() != std::byte{}
      || data.subspan(interlace_position).front() > std::byte{ 1 }) {
    return outcome::fail({ errc::invalid_archive, field::method });
  }
  auto const info = describe(layout, data.subspan(interlace_position).front() == std::byte{ 1 }, policy);
  if (auto const *error = info.error_if()) {
    if (error->code_ == errc::invalid_argument) { return outcome::fail({ errc::invalid_archive, field::plain_size }); }
    return info;
  }
  auto const &value = *info.value_if();
  if (value.pixel_bytes_ > policy.max_output_bytes_) {
    return outcome::fail({ errc::output_limit_exceeded, field::output });
  }
  if (value.workspace_bytes_ > policy.max_workspace_bytes_) {
    return outcome::fail({ errc::capacity_exceeded, field::workspace });
  }
  return info;
}

inline auto valid_type(bytes tag) noexcept -> bool
{
  auto const letter = [](std::byte value) -> bool {
    return (value >= std::byte{ 'a' } && value <= std::byte{ 'z' })
           || (value >= std::byte{ 'A' } && value <= std::byte{ 'Z' });
  };
  return std::ranges::all_of(tag, letter) && tag.subspan(2).front() <= std::byte{ 'Z' };
}
}// namespace dacoexec::detail::png

namespace dacoexec::png {
inline constexpr auto header_bytes = detail::png::prefix_size;

//! Check the signature and IHDR to size caller scratch. Replay the prefix to step.
inline auto inspect(std::span<std::byte const> prefix, limits const &policy = {}) noexcept -> result<header>
{
  namespace wire = detail::png;
  using outcome = result<header>;
  if (header_bytes > policy.max_input_bytes_) { return outcome::fail({ errc::input_limit_exceeded, field::input }); }
  if (prefix.size() < header_bytes) {
    return outcome::fail({ errc::truncated_input, field::signature, prefix.size() * wire::octet });
  }
  if (!std::ranges::equal(prefix.first(wire::signature.size()), wire::signature)) {
    return outcome::fail({ errc::invalid_archive, field::signature, 0 });
  }
  auto const chunk = prefix.subspan(wire::signature.size());
  if (wire::u32(chunk) != wire::header_data) {
    return outcome::fail({ errc::invalid_archive, field::payload_size, wire::signature.size() * wire::octet });
  }
  if (wire::u32(chunk, 4) != wire::ihdr) {
    return outcome::fail({ errc::invalid_archive,
      field::frame_tag,
      (wire::signature.size() + wire::chunk_header - wire::type_size) * wire::octet });
  }
  constexpr auto offset = wire::chunk_header + wire::header_data;
  if (detail::support::crc32(chunk.subspan(4, 4 + wire::header_data)) != wire::u32(chunk, offset)) {
    return outcome::fail({ errc::checksum_mismatch, field::checksum, (wire::signature.size() + offset) * wire::octet });
  }
  return wire::parse_header(chunk.subspan(wire::chunk_header, wire::header_data), policy);
}
}// namespace dacoexec::png
#endif
