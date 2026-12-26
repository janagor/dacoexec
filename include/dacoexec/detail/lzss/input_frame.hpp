//! DSS1 packs a 12-bit biased distance and a 4-bit biased length.
#ifndef DACOEXEC_LZSS_INPUT_FRAME_HPP
#define DACOEXEC_LZSS_INPUT_FRAME_HPP
#include <array>
#include <cstddef>
#include <cstdint>
#include <dacoexec/detail/codec/native_decoder.hpp>
#include <dacoexec/detail/codec/native_fields.hpp>
#include <dacoexec/detail/lz77/checked_match.hpp>
#include <dacoexec/detail/lz77/grouped_body.hpp>
#include <dacoexec/detail/lz77/window.hpp>
#include <dacoexec/detail/support/endian.hpp>
#include <span>

namespace dacoexec::detail::lzss {
struct profile
{
  static constexpr unsigned distance_bits = 12;
  static constexpr std::size_t window = 1U << distance_bits;
  static constexpr std::size_t longest = 18;
  static constexpr auto width = sizeof(std::uint16_t);
  static constexpr bool literal_flag = true;

  static auto unpack(std::span<std::byte const, width> bytes, std::uint64_t start) noexcept -> lz77::match_fields
  {
    std::size_t const word = support::read_u16_le(bytes);
    return { .distance_ = (word & (window - 1)) + 1,
      .length_ = (word >> distance_bits) + lz77::min_length,
      .distance_bit_ = start,
      .length_bit_ = start + distance_bits };
  }
};

using packed_body = lz77::grouped_body<profile>;
inline constexpr auto signature = codec::native_magic<std::array{ 'D', 'S', 'S', '1' }>;
using input_decoder = codec::native_decoder<packed_body, signature>;
}// namespace dacoexec::detail::lzss
#endif
