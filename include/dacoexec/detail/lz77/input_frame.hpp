//! D771 flag polarity and three-byte little-endian match representation.
#ifndef DACOEXEC_LZ77_INPUT_FRAME_HPP
#define DACOEXEC_LZ77_INPUT_FRAME_HPP
#include <array>
#include <cstddef>
#include <cstdint>
#include <dacoexec/detail/codec/native_decoder.hpp>
#include <dacoexec/detail/codec/native_fields.hpp>
#include <dacoexec/detail/lz77/checked_match.hpp>
#include <dacoexec/detail/lz77/grouped_body.hpp>
#include <dacoexec/detail/lz77/window.hpp>
#include <dacoexec/detail/support/byte.hpp>
#include <dacoexec/detail/support/endian.hpp>
#include <span>

namespace dacoexec::detail::lz77 {
struct profile
{
  static constexpr auto window = window_size;
  static constexpr auto longest = max_length;
  static constexpr auto width = sizeof(std::uint16_t) + 1;
  static constexpr bool literal_flag = false;

  static auto unpack(std::span<std::byte const, width> bytes, std::uint64_t start) noexcept -> match_fields
  {
    constexpr auto size = sizeof(std::uint16_t);
    return { .distance_ = support::read_u16_le(bytes.first<size>()),
      .length_ = std::to_integer<std::size_t>(bytes.back()) + min_length,
      .distance_bit_ = start,
      .length_bit_ = start + (size * support::bits_per_byte) };
  }
};

using packed_body = grouped_body<profile>;
inline constexpr auto signature = codec::native_magic<std::array{ 'D', '7', '7', '1' }>;
using input_decoder = codec::native_decoder<packed_body, signature>;
}// namespace dacoexec::detail::lz77
#endif
