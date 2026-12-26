//! \file
//! Inclusive interval conventions for the E1/E2/E3 binary arithmetic engine.
#ifndef DACOEXEC_ARITHMETIC_BINARY_COMMON_HPP
#define DACOEXEC_ARITHMETIC_BINARY_COMMON_HPP

#include <cstdint>
#include <dacoexec/detail/arithmetic/binary/model.hpp>
#include <limits>

namespace dacoexec::detail::arithmetic {
[[nodiscard]] inline auto binary_split(std::uint32_t low, std::uint32_t high, binary_model const &probabilities)
  -> std::uint32_t
{
  require_model(probabilities);
  return interval_split(low, high, probabilities);
}
}// namespace dacoexec::detail::arithmetic
#endif
