//! Non-allocating validation shared by native archive formats.
#ifndef DACOEXEC_CODEC_NATIVE_FIELDS_HPP
#define DACOEXEC_CODEC_NATIVE_FIELDS_HPP

#include <array>
#include <cstddef>
#include <cstdint>
#include <dacoexec/detail/codec/frame_header.hpp>
#include <dacoexec/detail/support/byte.hpp>
#include <dacoexec/result.hpp>
#include <limits>
#include <span>

namespace dacoexec::detail::codec {
enum class native_kind : std::uint8_t { raw = 0, compressed = 1, alternate = 2, third = 3, fourth = 4, end = 0xff };

struct native_header
{
  native_kind kind_ = native_kind::end;
  std::uint32_t uncompressed_size_ = 0;
  std::uint32_t payload_size_ = 0;
  std::uint32_t crc32_ = 0;
};

inline constexpr std::size_t native_max_frame = 16U << 20U;
inline constexpr std::size_t native_archive_size = 8;
using native_signature = std::array<std::byte, native_archive_size>;

template<std::array<char, 4> magic>
inline constexpr native_signature native_magic{ static_cast<std::byte>(std::get<0>(magic)),
  static_cast<std::byte>(std::get<1>(magic)),
  static_cast<std::byte>(std::get<2>(magic)),
  static_cast<std::byte>(std::get<3>(magic)) };

constexpr auto check_signature(std::span<std::byte const, native_archive_size> input,
  native_signature const &expected) noexcept -> result<void>
{
  for (std::size_t index = 0; index != input.size(); ++index) {
    if (input.subspan(index).front() != std::span(expected).subspan(index).front()) {
      constexpr auto magic_size = 4U;
      if (index < magic_size) { return result<void>::fail({ errc::invalid_archive, field::signature, 0 }); }
      return result<void>::fail({ errc::invalid_archive, field::reserved, index * support::bits_per_byte });
    }
  }
  return result<void>::success();
}

struct frame_budget
{
  std::size_t limit_ = 0;
  std::uint64_t remaining_ = std::numeric_limits<std::uint64_t>::max();
};

// The bit position follows the already consumed header. Legacy callers
// that do not track offsets supply the header width.
inline constexpr std::array single_profile{ 1U };
inline constexpr std::array two_profiles{ 1U, 1U };

// The nth entry is the minimum body length for compressed tag n+1.
// Frame profiles are a contiguous range in all supported native archives.
template<auto minima = single_profile>
constexpr auto checked_native_header(std::span<std::byte const, frame_header_size> input,
  frame_budget budget,
  std::uint64_t end = frame_header_size * support::bits_per_byte) noexcept -> result<native_header>
{
  using outcome = result<native_header>;
  constexpr auto width = frame_header_size * support::bits_per_byte;
  if (end < width) { return outcome::fail({ errc::invalid_argument, field::input }); }
  auto const reject = [end](field operation, std::size_t offset, errc code = errc::invalid_frame) -> outcome {
    return outcome::fail({ code, operation, end - width + (offset * support::bits_per_byte) });
  };
  auto const header = decode_frame_header<native_header>(input);
  auto const plain = header.uncompressed_size_;
  auto const payload = header.payload_size_;
  if (header.kind_ == native_kind::end) {
    if (plain != 0) { return reject(field::plain_size, size_field_offset); }
    if (payload != 0) { return reject(field::payload_size, payload_field_offset); }
    if (header.crc32_ != 0) { return reject(field::checksum, crc_field_offset); }
    return outcome::success(header);
  }
  auto const tag = static_cast<std::size_t>(header.kind_);
  if (tag > minima.size()) { return reject(field::frame_tag, 0); }
  if (plain == 0 || plain > native_max_frame) { return reject(field::plain_size, size_field_offset); }
  if (payload == 0 || payload > native_max_frame || (header.kind_ == native_kind::raw && plain != payload)) {
    return reject(field::payload_size, payload_field_offset);
  }
  if (plain > budget.limit_ || plain > budget.remaining_) {
    return reject(field::plain_size, size_field_offset, errc::output_limit_exceeded);
  }
  if (payload > budget.limit_) {
    return reject(field::payload_size, payload_field_offset, errc::output_limit_exceeded);
  }
  if (tag != 0 && payload < minima.at(tag - 1)) { return reject(field::payload_size, payload_field_offset); }
  return outcome::success(header);
}
}// namespace dacoexec::detail::codec
#endif
