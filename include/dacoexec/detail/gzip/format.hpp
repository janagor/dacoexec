//! Common RFC 1952 framing definitions.
#ifndef DACOEXEC_DETAIL_GZIP_FORMAT_HPP
#define DACOEXEC_DETAIL_GZIP_FORMAT_HPP
#include <array>
#include <cstddef>
#include <cstdint>
#include <span>

namespace dacoexec::detail::gzip {
inline constexpr std::array header{ std::byte{ 0x1f },
  std::byte{ 0x8b },
  std::byte{ 8 },
  std::byte{},
  std::byte{},
  std::byte{},
  std::byte{},
  std::byte{},
  std::byte{},
  std::byte{ 0xff } };
inline constexpr auto trailer_size = 2 * sizeof(std::uint32_t);

// Only the low 32 bits of the full uncompressed count are stored.
[[nodiscard]] constexpr auto isize(std::uint64_t total) noexcept -> std::uint32_t
{ return static_cast<std::uint32_t>(total); }

}// namespace dacoexec::detail::gzip
#endif
