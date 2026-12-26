//! LZ4 descriptor validation. Locations are relative to the initial FLG byte.
#ifndef DACOEXEC_DETAIL_LZ4_INPUT_DESCRIPTOR_HPP
#define DACOEXEC_DETAIL_LZ4_INPUT_DESCRIPTOR_HPP
#include <array>
#include <cstddef>
#include <cstdint>
#include <dacoexec/detail/lz4/xxh32.hpp>
#include <dacoexec/detail/support/byte.hpp>
#include <dacoexec/detail/support/endian.hpp>
#include <dacoexec/result.hpp>
#include <optional>
#include <span>

namespace dacoexec::detail::lz4 {
inline constexpr std::uint32_t stored_flag = 0x80000000U;
inline constexpr std::uint32_t frame_magic = 0x184d2204U;
inline constexpr std::uint32_t skip_magic = 0x184d2a50U;
inline constexpr std::uint32_t skip_mask = 0xfffffff0U;
inline constexpr std::byte version{ 0x40 };
inline constexpr std::byte independent{ 0x20 };
inline constexpr std::byte block_check{ 0x10 };
inline constexpr std::byte content_size{ 0x08 };
inline constexpr std::byte content_check{ 0x04 };
inline constexpr std::array<std::size_t, 4> maxima{ 65536, 262144, 1048576, 4194304 };
inline constexpr std::array identifiers{ std::byte{ 0x40 }, std::byte{ 0x50 }, std::byte{ 0x60 }, std::byte{ 0x70 } };

struct descriptor
{
  std::byte flags_{};
  std::size_t maximum_ = 0;
  std::optional<std::uint64_t> size_;

  [[nodiscard]] auto has(std::byte flag) const noexcept -> bool { return (flags_ & flag) != std::byte{}; }
};

[[nodiscard]] inline auto header_check(std::span<std::byte const> bytes) noexcept -> std::byte
{ return static_cast<std::byte>(checksum(bytes) >> support::bits_per_byte); }

inline constexpr std::size_t basic_descriptor = 2;
inline constexpr std::size_t sized_descriptor = basic_descriptor + sizeof(std::uint64_t);

[[nodiscard]] inline auto parse_descriptor(std::span<std::byte const> bytes, std::uint64_t start) noexcept
  -> result<descriptor>
{
  using outcome = result<descriptor>;
  constexpr std::byte version_mask{ 0xc0 };
  constexpr std::byte reserved{ 2 };
  constexpr std::byte dictionary_id{ 1 };
  constexpr auto bits = support::bits_per_byte;
  auto const missing = [&](field operation) noexcept -> outcome {
    return outcome::fail({ errc::truncated_input, operation, start + (bytes.size() * bits) });
  };
  if (bytes.size() < basic_descriptor) { return missing(bytes.empty() ? field::flags : field::window); }
  descriptor parsed{ .flags_ = bytes.front(), .size_ = std::nullopt };
  if ((parsed.flags_ & version_mask) != version || parsed.has(reserved)) {
    return outcome::fail({ errc::invalid_archive, field::flags, start });
  }
  if (parsed.has(dictionary_id)) { return outcome::fail({ errc::unsupported_coder, field::dictionary, start }); }
  for (std::size_t i = 0; i < identifiers.size(); ++i) {
    if (identifiers.at(i) == bytes.subspan(1).front()) { parsed.maximum_ = maxima.at(i); }
  }
  if (parsed.maximum_ == 0) { return outcome::fail({ errc::invalid_archive, field::window, start + bits }); }
  auto const size = parsed.has(content_size) ? sized_descriptor : basic_descriptor;
  if (bytes.size() < size) { return missing(field::plain_size); }
  if (size == sized_descriptor) {
    parsed.size_ = support::read_le<std::uint64_t>(bytes.subspan<basic_descriptor, sizeof(std::uint64_t)>());
  }
  if (bytes.size() == size) { return missing(field::header_checksum); }
  if (bytes.subspan(size).front() != header_check(bytes.first(size))) {
    return outcome::fail({ errc::checksum_mismatch, field::header_checksum, start + (size * bits) });
  }
  return outcome::success(parsed);
}
}// namespace dacoexec::detail::lz4
#endif
