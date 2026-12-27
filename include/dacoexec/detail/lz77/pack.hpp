//! D771 match fields in little-endian wire order.
#ifndef DACOEXEC_LZ77_PACK_HPP
#define DACOEXEC_LZ77_PACK_HPP
#include <array>
#include <cstddef>
#include <cstdint>
#include <dacoexec/detail/codec/native_candidate.hpp>
#include <dacoexec/detail/lz77/grouped_pack.hpp>
#include <dacoexec/detail/lz77/matcher.hpp>
#include <dacoexec/detail/lz77/profile.hpp>
#include <dacoexec/detail/lz77/window.hpp>
#include <dacoexec/detail/support/endian.hpp>
#include <span>

namespace dacoexec::detail::lz77 {
struct output_profile : wire_profile
{
  static auto match(token const &next) noexcept -> std::array<std::byte, width>
  {
    auto const bytes = support::write_u16_le(static_cast<std::uint16_t>(next.distance_));
    return { bytes.front(), bytes.back(), static_cast<std::byte>(next.length_ - min_length) };
  }
};

inline auto pack(std::span<std::byte const> input, std::span<std::byte> destination) -> std::size_t
{ return grouped_pack<output_profile>(input, destination); }

using candidate = codec::native_candidate<pack>;
}// namespace dacoexec::detail::lz77
#endif
