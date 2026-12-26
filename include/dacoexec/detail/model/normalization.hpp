//! \file
#ifndef DACOEXEC_MODEL_NORMALIZATION_HPP
#define DACOEXEC_MODEL_NORMALIZATION_HPP

#include <array>
#include <cstddef>
#include <cstdint>
#include <dacoexec/result.hpp>
#include <limits>

namespace dacoexec::detail::model {

inline constexpr unsigned max_precision_bits = 16;

struct frequency_share
{
  std::uint32_t quotient_;
  std::uint64_t remainder_;
};

struct proportional_share_parameters
{
  std::uint64_t count_;
  std::uint32_t slots_;
  std::uint64_t sum_;
  unsigned precision_;
};

// Computes count * slots / sum and its remainder without forming the product.
// The caller supplies count <= sum, sum > 0, and slots <= 2^precision.
[[nodiscard]] inline auto proportional_share(proportional_share_parameters parameters) noexcept -> frequency_share
{
  auto const [count, slots, sum, precision] = parameters;
  std::uint64_t remainder = 0;
  std::uint32_t quotient = 0;
  for (unsigned bit = precision + 1; bit != 0; --bit) {
    quotient *= 2;
    if (remainder >= sum - remainder) {
      remainder -= sum - remainder;
      ++quotient;
    } else {
      remainder += remainder;
    }
    if (((slots >> (bit - 1)) & 1U) != 0) {
      if (remainder >= sum - count) {
        remainder -= sum - count;
        ++quotient;
      } else {
        remainder += count;
      }
    }
  }
  return { .quotient_ = quotient, .remainder_ = remainder };
}

// Reserve one slot for each observed symbol, then apportion the remaining
// slots proportionally. Binary long division avoids overflowing count * slots.
template<std::size_t symbol_count>
[[nodiscard]] auto normalize_frequencies(std::array<std::uint64_t, symbol_count> const &counts,
  unsigned precision,
  std::array<std::uint32_t, symbol_count> &frequencies) noexcept -> result<void>
{
  if (precision == 0 || precision > max_precision_bits) {
    return result<void>::fail({ errc::invalid_argument, field::normalized_counts });
  }
  std::uint64_t sum = 0;
  std::uint32_t present = 0;
  for (auto count : counts) {
    if (count > std::numeric_limits<std::uint64_t>::max() - sum) {
      return result<void>::fail({ errc::numeric_overflow, field::normalized_counts });
    }
    sum += count;
    present += count != 0 ? 1U : 0U;
  }
  auto const total = std::uint32_t{ 1 } << precision;
  if (sum == 0 || present > total) { return result<void>::fail({ errc::invalid_argument, field::normalized_counts }); }
  auto const slots = total - present;
  frequencies.fill(0);
  std::array<std::uint64_t, symbol_count> remainders{};
  std::uint32_t assigned = 0;
  for (std::size_t symbol = 0; symbol < symbol_count; ++symbol) {
    auto const count = counts.at(symbol);
    if (count == 0) { continue; }
    auto const [quotient, remainder] = ::dacoexec::detail::model::proportional_share(
      { .count_ = count, .slots_ = slots, .sum_ = sum, .precision_ = precision });
    frequencies.at(symbol) = quotient + 1;
    remainders.at(symbol) = remainder;
    assigned += quotient + 1;
  }
  while (assigned < total) {
    std::size_t best = 0;
    for (std::size_t symbol = 0; symbol < symbol_count; ++symbol) {
      if (remainders.at(symbol) > remainders.at(best)) { best = symbol; }
    }
    ++frequencies.at(best);
    remainders.at(best) = 0;
    ++assigned;
  }
  return result<void>::success();
}

}// namespace dacoexec::detail::model
#endif// DACOEXEC_MODEL_NORMALIZATION_HPP
