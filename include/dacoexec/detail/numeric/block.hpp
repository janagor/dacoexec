//! Shared width and result limits for size-preserving numeric transforms.
#ifndef DACOEXEC_NUMERIC_BLOCK_HPP
#define DACOEXEC_NUMERIC_BLOCK_HPP

#include <cstddef>
#include <cstdint>
#include <dacoexec/error.hpp>
#include <vector>

namespace dacoexec::detail::numeric {
[[nodiscard]] constexpr auto valid_width(std::size_t width) noexcept -> bool
{
  return width == sizeof(std::uint8_t) || width == sizeof(std::uint16_t) || width == sizeof(std::uint32_t)
         || width == sizeof(std::uint64_t);
}

template<class Value> auto check_count(std::size_t count) -> void
{
  if (count > std::vector<Value>{}.max_size()) { throw exception(errc::capacity_exceeded); }
}
}// namespace dacoexec::detail::numeric
#endif// DACOEXEC_NUMERIC_BLOCK_HPP
