//! DCR1 uses one independent, initially uniform distribution per history.
#ifndef DACOEXEC_CONTEXT_RANGE_ROW_HPP
#define DACOEXEC_CONTEXT_RANGE_ROW_HPP

#include <array>
#include <cstddef>
#include <cstdint>
#include <dacoexec/detail/model/alphabet.hpp>

namespace dacoexec::detail::context_range {
inline constexpr auto alphabet = model::alphabet_size;
inline constexpr std::uint32_t threshold = 32768;

struct row
{
  std::array<std::uint16_t, alphabet> counts_{};
  std::uint32_t total_ = alphabet;

  row() noexcept { counts_.fill(1); }

  void observe(std::uint8_t symbol) noexcept
  {
    ++counts_.at(symbol);
    if (++total_ > threshold) {
      total_ = 0;
      for (auto &value : counts_) {
        value = static_cast<std::uint16_t>((value + 1U) / 2U);
        total_ += value;
      }
    }
  }
};

}// namespace dacoexec::detail::context_range
#endif
