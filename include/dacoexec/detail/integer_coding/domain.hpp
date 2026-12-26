#ifndef DACOEXEC_INTEGER_CODING_DOMAIN_HPP
#define DACOEXEC_INTEGER_CODING_DOMAIN_HPP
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

}// namespace dacoexec::detail::integer_coding
#endif
