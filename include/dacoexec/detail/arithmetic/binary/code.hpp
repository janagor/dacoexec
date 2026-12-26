//! Inclusive E1/E2/E3 interval, initialized and renormalized one bit at a time.
#ifndef DACOEXEC_ARITHMETIC_BINARY_CODE_HPP
#define DACOEXEC_ARITHMETIC_BINARY_CODE_HPP
#include <cstdint>
#include <dacoexec/detail/arithmetic/binary/parameters.hpp>
#include <dacoexec/result.hpp>

namespace dacoexec::detail::arithmetic {
class binary_code
{
  unsigned initial_ = binary_state_bits;
  std::uint32_t low_ = 0;
  std::uint32_t high_ = binary_initial_high;
  std::uint32_t code_ = 0;

public:
  [[nodiscard]] auto needs_bit() const noexcept -> bool
  {
    return initial_ != 0 || high_ < binary_half || low_ >= binary_half
           || (low_ >= binary_quarter && high_ < binary_three_quarters);
  }

  // Called only while initializing or normalizing.
  void feed(bool bit) noexcept
  {
    if (initial_ != 0) {
      --initial_;
    } else {
      auto const shifted = low_ >= binary_half ? binary_half : binary_quarter;
      auto const offset = high_ < binary_half ? 0U : shifted;
      low_ = (low_ - offset) << 1U;
      high_ = ((high_ - offset) << 1U) | 1U;
      code_ -= offset;
    }
    code_ = (code_ << 1U) | static_cast<unsigned>(bit);
  }

  [[nodiscard]] auto select(binary_model const &probabilities, std::uint64_t start) noexcept -> result<bool>
  {
    using outcome = result<bool>;
    if (!probabilities.valid()) { return outcome::fail({ errc::invalid_argument, field::normalized_counts }); }
    if (needs_bit()) { return outcome::fail({ errc::invalid_state, field::body, start }); }
    if (code_ < low_ || code_ > high_) { return outcome::fail({ errc::invalid_payload, field::body, start }); }
    auto const split = interval_split(low_, high_, probabilities);
    auto const bit = code_ >= split;
    if (bit) {
      low_ = split;
    } else {
      high_ = split - 1;
    }
    return outcome::success(bit);
  }

  [[nodiscard]] auto terminal() const noexcept -> bool
  { return !needs_bit() && code_ == (low_ < binary_quarter ? binary_quarter : binary_half); }
};
}// namespace dacoexec::detail::arithmetic
#endif
