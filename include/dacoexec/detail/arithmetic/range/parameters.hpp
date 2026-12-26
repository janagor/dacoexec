//! Shared unsigned byte range parameters.
#ifndef DACOEXEC_ARITHMETIC_RANGE_PARAMETERS_HPP
#define DACOEXEC_ARITHMETIC_RANGE_PARAMETERS_HPP
#include <cstddef>
#include <cstdint>
#include <limits>

namespace dacoexec::detail::arithmetic {
inline constexpr unsigned range_byte_bits = 8;
inline constexpr std::uint32_t range_byte_mask = 0xFFU;
inline constexpr std::uint32_t range_initial = std::numeric_limits<std::uint32_t>::max();
inline constexpr unsigned range_high_shift = 3 * range_byte_bits;
inline constexpr std::uint32_t range_normalization = 1U << range_high_shift;
inline constexpr std::uint32_t range_max_total = range_normalization;
inline constexpr std::size_t range_flush_bytes = 5;

[[nodiscard]] constexpr auto valid_total(std::uint32_t total) noexcept -> bool
{ return total != 0 && total <= range_max_total; }

[[nodiscard]] constexpr auto valid_interval(std::uint32_t start, std::uint32_t frequency, std::uint32_t total) noexcept
  -> bool
{ return valid_total(total) && frequency != 0 && start < total && frequency <= total - start; }
}// namespace dacoexec::detail::arithmetic
#endif
