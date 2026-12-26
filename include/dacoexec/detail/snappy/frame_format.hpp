//! Snappy framing and incremental masked CRC32C.
#ifndef DACOEXEC_DETAIL_SNAPPY_FRAME_FORMAT_HPP
#define DACOEXEC_DETAIL_SNAPPY_FRAME_FORMAT_HPP
#include <array>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <dacoexec/detail/snappy/format.hpp>
#include <dacoexec/detail/support/byte.hpp>
#include <dacoexec/detail/support/crc32.hpp>

namespace dacoexec::detail::snappy {
inline constexpr std::uint32_t chunk_limit = 65536;
inline constexpr unsigned identifier = 0xff;
inline constexpr unsigned skippable = 0x80;
inline constexpr unsigned stored = 1;
inline constexpr unsigned compressed = 0;
inline constexpr std::array magic{ std::byte{ 's' },
  std::byte{ 'N' },
  std::byte{ 'a' },
  std::byte{ 'P' },
  std::byte{ 'p' },
  std::byte{ 'Y' } };

class chunk_crc
{
  std::uint32_t value_ = support::crc32_mask;

public:
  void update(block plain) noexcept
  {
    constexpr std::uint32_t polynomial = 0x82f63b78U;
    static constexpr auto table = support::make_crc32_table(polynomial);
    for (auto byte : plain) {
      auto const index = static_cast<std::uint8_t>(value_ ^ std::to_integer<std::uint8_t>(byte));
      value_ = (value_ >> support::bits_per_byte) ^ table.at(index);
    }
  }

  [[nodiscard]] auto masked() const noexcept -> std::uint32_t
  {
    constexpr std::uint32_t delta = 0xa282ead8U;
    constexpr int rotation = 15;
    return std::rotr(~value_, rotation) + delta;
  }
};
}// namespace dacoexec::detail::snappy
#endif
