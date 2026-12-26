//! Reversible predictors for independent blocks of unsigned words.
#ifndef DACOEXEC_NUMERIC_PREDICT_HPP
#define DACOEXEC_NUMERIC_PREDICT_HPP

#include <climits>
#include <concepts>
#include <cstddef>
#include <cstdint>
#include <dacoexec/detail/numeric/block.hpp>
#include <dacoexec/result.hpp>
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
[[nodiscard]] constexpr auto residuals(std::span<Word, extent> input,
  std::span<std::remove_const_t<Word>> output) noexcept -> result<void>
{
  if (output.size() < input.size()) { return result<void>::fail({ errc::capacity_exceeded, field::output }); }
  using value = std::remove_const_t<Word>;
  value previous{};
  value difference{};
  std::size_t index = 0;
  for (auto current : input) {
    auto residual = static_cast<value>(static_cast<std::uint64_t>(current) - previous);
    if constexpr (mode == predictor::exclusive_or) { residual = static_cast<value>(current ^ previous); }
    if constexpr (mode == predictor::second) {
      if (index != 0) {
        auto const next = residual;
        residual = static_cast<value>(static_cast<std::uint64_t>(residual) - difference);
        difference = next;
      }
    }
    output.subspan(index++).front() = residual;
    previous = current;
  }
  return result<void>::success();
}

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
[[nodiscard]] constexpr auto restore(std::span<Word, extent> input,
  std::span<std::remove_const_t<Word>> output) noexcept -> result<void>
{
  if (output.size() < input.size()) { return result<void>::fail({ errc::capacity_exceeded, field::output }); }
  using value = std::remove_const_t<Word>;
  value previous{};
  value difference{};
  std::size_t index = 0;
  for (auto residual : input) {
    if constexpr (mode == predictor::exclusive_or) {
      previous = static_cast<value>(previous ^ residual);
    } else {
      if constexpr (mode == predictor::second) {
        if (index != 0) {
          difference = static_cast<value>(static_cast<std::uint64_t>(difference) + residual);
          residual = difference;
        }
      }
      previous = static_cast<value>(static_cast<std::uint64_t>(previous) + residual);
    }
    output.subspan(index++).front() = previous;
  }
  return result<void>::success();
}

}// namespace dacoexec::detail::numeric
#endif// DACOEXEC_NUMERIC_PREDICT_HPP
