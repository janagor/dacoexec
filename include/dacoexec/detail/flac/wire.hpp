//! Native FLAC STREAMINFO, predictor coefficients and packed sample conventions.
#ifndef DACOEXEC_DETAIL_FLAC_WIRE_HPP
#define DACOEXEC_DETAIL_FLAC_WIRE_HPP
#include <algorithm>
#include <array>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <dacoexec/detail/support/big_endian.hpp>
#include <dacoexec/detail/support/endian.hpp>
#include <dacoexec/pcm.hpp>
#include <limits>
#include <span>

namespace dacoexec::flac {
inline constexpr unsigned digest_bytes = 16;
using digest = std::array<std::byte, digest_bytes>;
inline constexpr unsigned maximum_rate = (1U << 20U) - 1;
inline constexpr unsigned maximum_block = 65535;
inline constexpr unsigned minimum_block = 16;
inline constexpr std::uint64_t maximum_samples = (std::uint64_t{ 1 } << 36U) - 1;

struct limits
{
  std::uint64_t max_output_bytes_ = std::numeric_limits<std::uint64_t>::max();
  std::uint64_t max_input_bytes_ = std::numeric_limits<std::uint64_t>::max();
  std::uint64_t max_metadata_bytes_ = std::numeric_limits<std::uint64_t>::max();
  std::uint64_t max_frames_ = std::numeric_limits<std::uint64_t>::max();
  std::uint64_t max_samples_ = std::numeric_limits<std::uint64_t>::max();
  unsigned max_block_size_ = maximum_block;
  unsigned max_channels_ = pcm::maximum_channels;
  unsigned max_sample_rate_ = maximum_rate;
};

struct stream_info
{
  pcm::layout format_{};
  unsigned min_block_{};
  unsigned max_block_{};
  unsigned min_frame_bytes_{};
  unsigned max_frame_bytes_{};
  digest md5_{};
  constexpr auto operator==(stream_info const &) const noexcept -> bool = default;
};
}// namespace dacoexec::flac

namespace dacoexec::detail::flac {
using dacoexec::flac::limits;
using dacoexec::flac::stream_info;
using dacoexec::flac::digest;
using dacoexec::flac::maximum_block;
using dacoexec::flac::minimum_block;
using dacoexec::flac::maximum_samples;
using dacoexec::flac::maximum_rate;
using bytes = std::span<std::byte const>;
using page = std::span<std::byte>;
using status = result<void>;
// NOLINTBEGIN(cppcoreguidelines-avoid-magic-numbers,readability-magic-numbers) RFC 9639 sections 8, 9.
inline constexpr unsigned octet = 8;
inline constexpr unsigned header_bytes = 42;
inline constexpr unsigned stream_info_bytes = 34;
inline constexpr unsigned md5_offset = 26 * octet;
inline constexpr unsigned side_left = 8;
inline constexpr unsigned side_right = 9;
inline constexpr unsigned mid_side = 10;
inline constexpr unsigned lpc_order = 32;
inline constexpr unsigned min_depth = 4;
inline constexpr std::array marker{ std::byte{ 'f' }, std::byte{ 'L' }, std::byte{ 'a' }, std::byte{ 'C' } };
inline constexpr std::array<std::array<std::int64_t, 4>, 5> fixed{
  { { 0, 0, 0, 0 }, { 1, 0, 0, 0 }, { 2, -1, 0, 0 }, { 3, -3, 1, 0 }, { 4, -6, 4, -1 } }
};

constexpr auto value(bytes data) noexcept -> unsigned
{
  unsigned number{};
  for (auto byte : data) { number = (number << octet) | std::to_integer<unsigned>(byte); }
  return number;
}

// NOLINTNEXTLINE(bugprone-easily-swappable-parameters) Signed sample and bit depth.
constexpr auto fits(std::int64_t sample, unsigned width) noexcept -> bool
{
  auto const limit = static_cast<std::int64_t>(std::uint64_t{ 1 } << (width - 1));
  return sample >= -limit && sample < limit;
}

// Sign extend a field of one through 33 bits. No arithmetic on signed minima.
// NOLINTNEXTLINE(bugprone-easily-swappable-parameters) Unsigned field and bit count.
constexpr auto signed_value(std::uint64_t raw, unsigned width) noexcept -> std::int64_t
{
  auto const half = std::uint64_t{ 1 } << (width - 1);
  return static_cast<std::int64_t>(raw ^ half) - static_cast<std::int64_t>(half);
}

constexpr auto pack(std::int64_t sample) noexcept -> std::array<std::byte, 4>
{ return support::write_u32_le(static_cast<std::uint32_t>(sample)); }

constexpr auto unpack(bytes data) noexcept -> std::int64_t
{
  std::uint64_t raw{};
  unsigned shift{};
  for (auto byte : data) {
    raw |= std::to_integer<std::uint64_t>(byte) << shift;
    shift += octet;
  }
  return signed_value(raw, shift);
}

constexpr auto number_size(std::uint64_t number) noexcept -> unsigned
{
  constexpr std::array<unsigned, 7> widths{ 7, 11, 16, 21, 26, 31, 36 };
  for (unsigned i = 0; i < widths.size(); ++i) {
    if (number < (std::uint64_t{ 1 } << widths.at(i))) { return i + 1; }
  }
  return 0;
}

// NOLINTEND(cppcoreguidelines-avoid-magic-numbers,readability-magic-numbers)
}// namespace dacoexec::detail::flac
#endif
