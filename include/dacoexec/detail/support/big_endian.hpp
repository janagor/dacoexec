#ifndef DACOEXEC_DETAIL_SUPPORT_BIG_ENDIAN_HPP
#define DACOEXEC_DETAIL_SUPPORT_BIG_ENDIAN_HPP
#include <algorithm>
#include <array>
#include <concepts>
#include <cstddef>
#include <cstdint>
#include <dacoexec/detail/support/byte.hpp>
#include <span>

namespace dacoexec::detail::support {
template<std::unsigned_integral T> constexpr auto read_be(std::span<std::byte const, sizeof(T)> bytes) noexcept -> T
{
  std::uint64_t value = 0;
  for (auto byte : bytes) { value = (value << bits_per_byte) | std::to_integer<unsigned>(byte); }
  return static_cast<T>(value);
}

template<std::unsigned_integral T> constexpr auto write_be(T value) noexcept -> std::array<std::byte, sizeof(T)>
{
  std::array<std::byte, sizeof(T)> result{};
  auto offset = sizeof(T);
  std::ranges::generate(
    result, [&]() -> std::byte { return static_cast<std::byte>(value >> (--offset * bits_per_byte)); });
  return result;
}
}// namespace dacoexec::detail::support
#endif
