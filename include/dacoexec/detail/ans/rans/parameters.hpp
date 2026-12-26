#ifndef DACOEXEC_RANS_PARAMETERS_HPP
#define DACOEXEC_RANS_PARAMETERS_HPP
#include <cstddef>
#include <cstdint>
#include <dacoexec/detail/support/byte.hpp>

namespace dacoexec::detail::ans::rans {
inline constexpr std::uint32_t lower_bound = 1U << 23U;
inline constexpr unsigned byte_bits = dacoexec::detail::support::bits_per_byte;
inline constexpr std::uint32_t radix = 1U << byte_bits;
inline constexpr std::uint32_t byte_mask = radix - 1;
inline constexpr std::size_t state_bytes = sizeof(std::uint32_t);

inline constexpr std::size_t interleaved_lanes = 4;

}// namespace dacoexec::detail::ans::rans
#endif
