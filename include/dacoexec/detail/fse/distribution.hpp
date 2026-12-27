//! Normalized counts and the variable-length count code.
#ifndef DACOEXEC_DETAIL_FSE_DISTRIBUTION_HPP
#define DACOEXEC_DETAIL_FSE_DISTRIBUTION_HPP
#include <array>
#include <bit>
#include <dacoexec/detail/model/alphabet.hpp>

namespace dacoexec::detail::fse {
inline constexpr unsigned min_log = 5;
inline constexpr unsigned max_log = 12;
inline constexpr unsigned encoder_log = 10;
inline constexpr unsigned octet = 8;
inline constexpr unsigned log_bits = 4;
inline constexpr unsigned run_group = 3;

struct distribution
{
  unsigned log_ = encoder_log;
  std::array<int, model::alphabet_size> counts_{};

  [[nodiscard]] auto size() const noexcept -> unsigned
  {
    if (log_ < min_log || log_ > max_log) { return 0; }
    return 1U << log_;
  }

  [[nodiscard]] auto valid() const noexcept -> bool
  {
    auto remaining = size();
    unsigned active = 0;
    for (auto count : counts_) {
      if (count < -1) { return false; }
      auto const slots = count == -1 ? 1U : static_cast<unsigned>(count);
      if (slots > remaining) { return false; }
      remaining -= slots;
      if (slots != 0) { ++active; }
    }
    return remaining == 0 && active >= 2;
  }
};

// Each value is count + 1 in [0, remaining + 1]. The first cutoff
// values use one fewer bit. A zero count starts a run of omitted zeros.
struct count_code
{
  explicit count_code(unsigned remaining)
    : threshold_(std::bit_floor(remaining + 1)), width_(static_cast<unsigned>(std::bit_width(threshold_)) - 1U),
      cutoff_((2 * threshold_) - remaining - 2)
  {}

  unsigned threshold_;
  unsigned width_;
  unsigned cutoff_;
};
}// namespace dacoexec::detail::fse
#endif
