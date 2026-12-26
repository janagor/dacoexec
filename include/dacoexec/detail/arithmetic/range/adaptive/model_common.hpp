//! \file
//! Shared adaptive byte-model intervals and deterministic frequency rules.
#ifndef DACOEXEC_ARITHMETIC_ADAPTIVE_MODEL_COMMON_HPP
#define DACOEXEC_ARITHMETIC_ADAPTIVE_MODEL_COMMON_HPP

#include <dacoexec/detail/arithmetic/range/parameters.hpp>
#include <dacoexec/detail/model/alphabet.hpp>
#include <dacoexec/result.hpp>

#include <array>
#include <cstdint>

namespace dacoexec::detail::arithmetic {
using adaptive_frequency_table = std::array<std::uint32_t, model::alphabet_size>;
inline constexpr std::uint32_t adaptive_rescale_threshold = 1U << 15U;
static_assert(adaptive_rescale_threshold + 1 <= range_max_total);

struct adaptive_interval
{
  std::uint32_t cumulative_;
  std::uint32_t frequency_;
  std::uint32_t total_;
};

inline void rescale_adaptive_frequencies(adaptive_frequency_table &frequencies) noexcept
{
  for (auto &frequency : frequencies) { frequency = (frequency + 1U) / 2U; }
}

inline auto adaptive_symbol(auto const &probabilities, std::uint32_t slot) noexcept -> result<std::uint8_t>
{
  using outcome = result<std::uint8_t>;
  if (slot >= probabilities.total()) { return outcome::fail({ errc::invalid_argument, field::normalized_counts }); }
  return outcome::success(probabilities.find_symbol(slot));
}
}// namespace dacoexec::detail::arithmetic
#endif// DACOEXEC_ARITHMETIC_ADAPTIVE_MODEL_COMMON_HPP
