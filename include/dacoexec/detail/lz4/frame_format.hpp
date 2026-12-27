//! LZ4 frame flags, block size identifiers and descriptor checksum.
#ifndef DACOEXEC_DETAIL_LZ4_FRAME_FORMAT_HPP
#define DACOEXEC_DETAIL_LZ4_FRAME_FORMAT_HPP
#include <array>
#include <cstddef>
#include <cstdint>
#include <dacoexec/detail/lz4/xxh32.hpp>
#include <dacoexec/detail/support/byte.hpp>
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

[[nodiscard]] inline auto header_check(std::span<std::byte const> bytes) noexcept -> std::byte
{ return static_cast<std::byte>(checksum(bytes) >> support::bits_per_byte); }
}// namespace dacoexec::detail::lz4
#endif
