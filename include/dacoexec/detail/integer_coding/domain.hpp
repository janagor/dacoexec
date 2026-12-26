#ifndef DACOEXEC_INTEGER_CODING_DOMAIN_HPP
#define DACOEXEC_INTEGER_CODING_DOMAIN_HPP
#include <array>
#include <cstddef>
#include <cstdint>
#include <limits>

namespace dacoexec::detail::integer_coding {
inline constexpr unsigned integer_bits = std::numeric_limits<std::uint64_t>::digits;
inline constexpr std::uint64_t default_max_unary_bits = std::numeric_limits<std::uint64_t>::max();

/** Maximum unary prefix per value, excluding its zero; defaults to unrestricted. */
struct decode_limits
{
  std::uint64_t max_unary_bits_ = default_max_unary_bits;
};

// F2 through F93 fit. Stop before computing F94.
inline constexpr std::size_t weight_count = 92;
inline constexpr auto weights = []() -> std::array<std::uint64_t, weight_count> {
  std::array<std::uint64_t, weight_count> result{ 1, 2 };
  for (std::size_t i = 2; i < weight_count; ++i) { result.at(i) = result.at(i - 1) + result.at(i - 2); }
  return result;
}();
static_assert(UINT64_MAX - weights.back() < weights.at(weights.size() - 2));

inline constexpr unsigned octet_bits = 8;
inline constexpr unsigned group_bits = 7;
inline constexpr unsigned group_mask = 127;
inline constexpr unsigned continuation = 128;
inline constexpr unsigned group_sign = 64;
inline constexpr unsigned last_shift = 63;
inline constexpr auto ones = UINT64_MAX;

}// namespace dacoexec::detail::integer_coding
#endif
