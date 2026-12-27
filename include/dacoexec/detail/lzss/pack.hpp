//! DSS1 packs both match fields in one word.
#ifndef DACOEXEC_LZSS_PACK_HPP
#define DACOEXEC_LZSS_PACK_HPP
#include <array>
#include <cstddef>
#include <cstdint>
#include <dacoexec/detail/codec/native_candidate.hpp>
#include <dacoexec/detail/lz77/grouped_pack.hpp>
#include <dacoexec/detail/lz77/matcher.hpp>
#include <dacoexec/detail/lz77/window.hpp>
#include <dacoexec/detail/lzss/profile.hpp>
#include <dacoexec/detail/support/endian.hpp>
#include <span>

namespace dacoexec::detail::lzss {
struct output_profile : wire_profile
{
  static auto match(lz77::token const &next) noexcept -> std::array<std::byte, width>
  {
    auto const packed = ((next.length_ - lz77::min_length) << distance_bits) | (next.distance_ - 1);
    return support::write_u16_le(static_cast<std::uint16_t>(packed));
  }
};

inline auto pack(std::span<std::byte const> input, std::span<std::byte> destination) -> std::size_t
{ return lz77::grouped_pack<output_profile>(input, destination); }

using candidate = codec::native_candidate<pack>;
}// namespace dacoexec::detail::lzss
#endif
