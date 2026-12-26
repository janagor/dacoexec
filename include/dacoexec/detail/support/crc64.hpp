//! Reflected CRC-64/XZ. Pass zero for the first page.
#ifndef DACOEXEC_DETAIL_SUPPORT_CRC64_HPP
#define DACOEXEC_DETAIL_SUPPORT_CRC64_HPP
#include <array>
#include <cstddef>
#include <cstdint>
#include <dacoexec/detail/support/byte.hpp>
#include <span>

namespace dacoexec::detail::support {
inline constexpr std::uint64_t crc64_xz_polynomial = 0xc96c5795d7870f42ULL;
inline constexpr auto crc64_xz_table = []() constexpr -> auto {
  std::array<std::uint64_t, 1U << bits_per_byte> table{};
  for (std::size_t index = 0; index < table.size(); ++index) {
    auto value = static_cast<std::uint64_t>(index);
    for (unsigned bit = 0; bit < bits_per_byte; ++bit) {
      value = (value >> 1U) ^ ((value & 1U) != 0 ? crc64_xz_polynomial : 0U);
    }
    table.at(index) = value;
  }
  return table;
}();

[[nodiscard]] inline auto extend_crc64_xz(std::uint64_t previous, std::span<std::byte const> bytes) noexcept
  -> std::uint64_t
{
  auto value = ~previous;
  for (auto byte : bytes) {
    auto const index = static_cast<std::uint8_t>(value ^ std::to_integer<std::uint8_t>(byte));
    value = (value >> bits_per_byte) ^ crc64_xz_table.at(index);
  }
  return ~value;
}
}// namespace dacoexec::detail::support
#endif
