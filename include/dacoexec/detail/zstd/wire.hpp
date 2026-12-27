//! RFC 8878 constants, lengths and predefined distributions.
#ifndef DACOEXEC_DETAIL_ZSTD_WIRE_HPP
#define DACOEXEC_DETAIL_ZSTD_WIRE_HPP
#include <algorithm>
#include <array>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <dacoexec/detail/fse/distribution.hpp>
#include <dacoexec/detail/support/endian.hpp>
#include <dacoexec/result.hpp>
#include <limits>
#include <span>

namespace dacoexec::detail::zstd {
using bytes = std::span<std::byte const>;
using status = result<void>;
inline constexpr std::size_t max_block = 1U << 17U;
inline constexpr std::uint32_t magic = 0xfd2fb528U;
inline constexpr std::uint32_t skippable = 0x184d2a50U;
inline constexpr unsigned octet = support::bits_per_byte;
inline constexpr unsigned checksum_flag = 4;
inline constexpr unsigned segment_flag = 32;
inline constexpr unsigned reserved_flag = 8;
inline constexpr unsigned max_offset = 31;
inline constexpr unsigned max_depth = 11;
inline constexpr std::size_t alphabet = 256;

inline auto first(bytes source) noexcept -> unsigned { return std::to_integer<unsigned>(source.front()); }

inline auto little(bytes source) noexcept -> std::uint64_t
{
  std::uint64_t value = 0;
  unsigned shift = 0;
  for (auto part : source) {
    value |= std::to_integer<std::uint64_t>(part) << shift;
    shift += octet;
  }
  return value;
}

inline auto invalid(field item) noexcept -> status { return status::fail({ errc::invalid_payload, item }); }

// RFC 8878 sections 3.1.1.3.2.1.1 and 3.1.1.3.2.2.
// NOLINTBEGIN(cppcoreguidelines-avoid-magic-numbers,readability-magic-numbers) Wire tables.
// clang-format off
inline constexpr std::array<unsigned, 36> literal_bits{
    0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0,
    1, 1, 1, 1, 2, 2, 3, 3, 4, 6, 7, 8, 9, 10, 11, 12,
    13, 14, 15, 16
  };
inline constexpr std::array<unsigned, 53> match_bits{
    0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0,
    0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0,
    1, 1, 1, 1, 2, 2, 3, 3, 4, 4, 5, 7, 8, 9, 10, 11,
    12, 13, 14, 15, 16
  };

// clang-format on

constexpr auto baselines(auto widths, unsigned next) noexcept -> decltype(widths)
{
  for (auto &width : widths) {
    auto const size = 1U << width;
    width = next;
    next += size;
  }
  return widths;
}

inline constexpr auto literal_base = baselines(literal_bits, 0);
inline constexpr auto match_base = baselines(match_bits, 3);
// clang-format off
inline constexpr fse::distribution literals_default{ .log_ = 6,
  .counts_ = {
    4, 3, 2, 2, 2, 2, 2, 2, 2, 2, 2, 2, 2, 1, 1, 1,
    2, 2, 2, 2, 2, 2, 2, 2, 2, 3, 2, 1, 1, 1, 1, 1,
    -1, -1, -1, -1
  } };
inline constexpr fse::distribution matches_default{ .log_ = 6,
  .counts_ = {
    1, 4, 3, 2, 2, 2, 2, 2, 2, 1, 1, 1, 1, 1, 1, 1,
    1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1,
    1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, -1, -1,
    -1, -1, -1, -1, -1
  } };
inline constexpr fse::distribution offsets_default{ .log_ = 5,
  .counts_ = {
    1, 1, 1, 1, 1, 1, 2, 2, 2, 1, 1, 1, 1, 1, 1, 1,
    1, 1, 1, 1, 1, 1, 1, 1, -1, -1, -1, -1, -1
  } };
// clang-format on
static_assert(literal_base.back() == 65536 && match_base.back() == 65539);
// NOLINTEND(cppcoreguidelines-avoid-magic-numbers,readability-magic-numbers)
}// namespace dacoexec::detail::zstd
#endif
