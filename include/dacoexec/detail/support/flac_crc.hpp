//! Unreflected CRCs with zero initial state, RFC 9639 sections 9.1.8 and 9.3.
#ifndef DACOEXEC_DETAIL_SUPPORT_FLAC_CRC_HPP
#define DACOEXEC_DETAIL_SUPPORT_FLAC_CRC_HPP
#include <array>
#include <cstddef>
#include <cstdint>
#include <dacoexec/detail/support/byte.hpp>
#include <span>

namespace dacoexec::detail::support {
template<unsigned width, unsigned polynomial>
inline constexpr auto msb_crc_table = []() constexpr -> auto {
  std::array<unsigned, 1U << bits_per_byte> table{};
  constexpr auto top = 1U << (width - 1);
  for (unsigned i = 0; i < table.size(); ++i) {
    auto value = i << (width - bits_per_byte);
    for (unsigned bit = 0; bit < bits_per_byte; ++bit) {
      value = (value << 1U) ^ ((value & top) != 0 ? polynomial : 0U);
    }
    table.at(i) = value & ((1U << width) - 1U);
  }
  return table;
}();

inline constexpr unsigned flac_header_polynomial = 0x07;
inline constexpr unsigned flac_frame_polynomial = 0x8005;

[[nodiscard]] constexpr auto extend_flac_crc8(std::uint8_t previous, std::span<std::byte const> bytes) noexcept
  -> std::uint8_t
{
  for (auto byte : bytes) {
    auto const index = previous ^ std::to_integer<unsigned>(byte);
    previous = static_cast<std::uint8_t>(msb_crc_table<bits_per_byte, flac_header_polynomial>.at(index));
  }
  return previous;
}

[[nodiscard]] constexpr auto extend_flac_crc16(std::uint16_t previous, std::span<std::byte const> bytes) noexcept
  -> std::uint16_t
{
  for (auto byte : bytes) {
    auto const index = (static_cast<unsigned>(previous) >> bits_per_byte) ^ std::to_integer<unsigned>(byte);
    previous = static_cast<std::uint16_t>((static_cast<unsigned>(previous) << bits_per_byte)
                                          ^ msb_crc_table<2 * bits_per_byte, flac_frame_polynomial>.at(index));
  }
  return previous;
}
}// namespace dacoexec::detail::support
#endif
