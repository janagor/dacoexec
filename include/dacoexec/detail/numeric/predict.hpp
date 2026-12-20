//! Reversible predictors for independent blocks of unsigned words.
#ifndef DACOEXEC_NUMERIC_PREDICT_HPP
#define DACOEXEC_NUMERIC_PREDICT_HPP

#include <climits>
#include <concepts>
#include <cstddef>
#include <cstdint>
#include <dacoexec/detail/numeric/block.hpp>
#include <limits>
#include <numeric>
#include <span>
#include <type_traits>
#include <vector>

namespace dacoexec::detail::numeric {
template<class Word>
concept word = std::unsigned_integral<Word> && !std::is_volatile_v<Word> && valid_width(sizeof(Word))
               && std::numeric_limits<Word>::digits == sizeof(Word) * CHAR_BIT;

enum class predictor : std::uint8_t { first, second, exclusive_or };

template<predictor mode, word Word, std::size_t extent>
[[nodiscard]] auto encode(std::span<Word, extent> input) -> std::vector<std::remove_const_t<Word>>
{
  if (input.empty()) { return {}; }
  using value = std::remove_const_t<Word>;
  check_count<value>(input.size());
  std::vector<value> output(input.size());
  // Widen before arithmetic to avoid signed promotion, then reduce each result to the original width.
  auto const difference = [](std::uint64_t current, std::uint64_t previous) -> value {
    if constexpr (mode == predictor::exclusive_or) { return static_cast<value>(current ^ previous); }
    return static_cast<value>(current - previous);
  };
  std::adjacent_difference(input.begin(), input.end(), output.begin(), difference);
  if constexpr (mode == predictor::second) {
    // Leave the original word outside the second pass. Its successor is copied unchanged.
    if (output.size() > 2) {
      auto const first = output.begin() + 1;
      std::adjacent_difference(first, output.end(), first, difference);
    }
  }
  return output;
}

template<predictor mode, word Word, std::size_t extent>
[[nodiscard]] auto decode(std::span<Word, extent> input) -> std::vector<std::remove_const_t<Word>>
{
  using value = std::remove_const_t<Word>;
  check_count<value>(input.size());
  std::vector<value> output(input.begin(), input.end());
  auto const restore = [](std::uint64_t previous, std::uint64_t residual) -> value {
    if constexpr (mode == predictor::exclusive_or) { return static_cast<value>(previous ^ residual); }
    return static_cast<value>(previous + residual);
  };
  if constexpr (mode == predictor::second) {
    if (output.size() > 2) {
      auto const first = output.begin() + 1;
      std::partial_sum(first, output.end(), first, restore);
    }
  }
  std::partial_sum(output.begin(), output.end(), output.begin(), restore);
  return output;
}
}// namespace dacoexec::detail::numeric
#endif// DACOEXEC_NUMERIC_PREDICT_HPP
