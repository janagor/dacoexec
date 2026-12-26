//! Native FLAC STREAMINFO, predictor coefficients and packed sample conventions.
#ifndef DACOEXEC_DETAIL_FLAC_WIRE_HPP
#define DACOEXEC_DETAIL_FLAC_WIRE_HPP
#include <algorithm>
#include <array>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <dacoexec/detail/bit/input.hpp>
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

constexpr auto check_prefix(bytes file) noexcept -> status
{
  if (!std::ranges::equal(file.first(4), marker)) {
    return status::fail({ errc::invalid_archive, field::signature, 0 });
  }
  if ((file.subspan(4).front() & std::byte{ 127 }) != std::byte{}) {
    return status::fail({ errc::invalid_archive, field::block_type, 33 });
  }
  if (value(file.subspan(5, 3)) != stream_info_bytes) {
    return status::fail({ errc::invalid_archive, field::payload_size, 40 });
  }
  return status::success();
}

constexpr auto parse_stream_info(bytes file) noexcept -> result<stream_info>
{
  using parsed = result<stream_info>;
  stream_info info{};
  info.min_block_ = support::read_be<std::uint16_t>(file.subspan(8).first<2>());
  info.max_block_ = support::read_be<std::uint16_t>(file.subspan(10).first<2>());
  info.min_frame_bytes_ = value(file.subspan(12, 3));
  info.max_frame_bytes_ = value(file.subspan(15, 3));
  if (info.min_block_ < minimum_block) { return parsed::fail({ errc::invalid_archive, field::block_count, 64 }); }
  if (info.max_block_ < info.min_block_) { return parsed::fail({ errc::invalid_archive, field::block_count, 80 }); }
  if (info.max_frame_bytes_ != 0 && info.min_frame_bytes_ > info.max_frame_bytes_) {
    return parsed::fail({ errc::invalid_archive, field::payload_size, 120 });
  }
  bit::input reader;
  auto const reset = reader.reset(file.subspan(18, 8), 64);
  if (auto const *bad = reset.error_if()) { return parsed::fail(*bad); }
  auto const rate = reader.read_bits(20);
  if (auto const *bad = rate.error_if()) { return parsed::fail(*bad); }
  auto const channels = reader.read_bits(3);
  if (auto const *bad = channels.error_if()) { return parsed::fail(*bad); }
  auto const depth = reader.read_bits(5);
  if (auto const *bad = depth.error_if()) { return parsed::fail(*bad); }
  auto const frames = reader.read_bits(36);
  if (auto const *bad = frames.error_if()) { return parsed::fail(*bad); }
  auto &format = info.format_;
  format.sample_rate_ = static_cast<unsigned>(*rate.value_if());
  format.channels_ = 1 + static_cast<unsigned>(*channels.value_if());
  format.bits_per_sample_ = 1 + static_cast<unsigned>(*depth.value_if());
  format.sample_frames_ = *frames.value_if();
  if (format.sample_rate_ == 0) { return parsed::fail({ errc::unsupported_coder, field::method, 144 }); }
  if (format.bits_per_sample_ < min_depth) { return parsed::fail({ errc::invalid_archive, field::flags, 167 }); }
  std::ranges::copy(file.subspan(26, 16), info.md5_.begin());
  return parsed::success(info);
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

namespace dacoexec::flac {
[[nodiscard]] constexpr auto inspect(std::span<std::byte const> file) noexcept -> result<stream_info>
{
  if (file.size() >= detail::flac::octet) {
    auto const prefix = detail::flac::check_prefix(file);
    if (auto const *bad = prefix.error_if()) { return result<stream_info>::fail(*bad); }
  }
  if (file.size() < detail::flac::header_bytes) {
    return result<stream_info>::fail({ errc::truncated_input, field::input, file.size() * detail::flac::octet });
  }
  return detail::flac::parse_stream_info(file);
}
}// namespace dacoexec::flac
#endif
