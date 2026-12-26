//! Shared width and result limits for size-preserving numeric transforms.
#ifndef DACOEXEC_NUMERIC_BLOCK_HPP
#define DACOEXEC_NUMERIC_BLOCK_HPP

#include <cstddef>
#include <cstdint>

namespace dacoexec::detail::numeric {
[[nodiscard]] constexpr auto valid_width(std::size_t width) noexcept -> bool
{
  return width == sizeof(std::uint8_t) || width == sizeof(std::uint16_t) || width == sizeof(std::uint32_t)
         || width == sizeof(std::uint64_t);
}

}// namespace dacoexec::detail::numeric
#endif// DACOEXEC_NUMERIC_BLOCK_HPP
