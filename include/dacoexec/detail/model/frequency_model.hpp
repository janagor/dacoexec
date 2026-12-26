//! \file
//! Immutable normalized integer probability models for entropy codecs.
#ifndef DACOEXEC_MODEL_FREQUENCY_MODEL_HPP
#define DACOEXEC_MODEL_FREQUENCY_MODEL_HPP

#include <array>
#include <cstddef>
#include <cstdint>
#include <dacoexec/detail/model/frequency.hpp>
#include <dacoexec/detail/model/normalization.hpp>
#include <dacoexec/error.hpp>
#include <stdexcept>
#include <utility>

namespace dacoexec::detail::model {
inline constexpr unsigned default_precision_bits = 12;

template<std::size_t symbol_count> class frequency_model
{
public:
  using table_type = std::array<std::uint32_t, symbol_count>;

  explicit frequency_model(table_type frequencies, unsigned precision = default_precision_bits)
    : frequencies_(frequencies), precision_bits_(precision)
  {
    if (precision == 0 || precision > max_precision_bits) {
      throw ::dacoexec::exception(::dacoexec::errc::invalid_argument, "Invalid model precision");
    }
    std::uint64_t sum = 0;
    for (std::size_t symbol = 0; symbol < symbol_count; ++symbol) {
      cumulative_.at(symbol) = static_cast<std::uint32_t>(sum);
      sum += frequencies_.at(symbol);
      if (sum > total()) {
        throw ::dacoexec::exception(::dacoexec::errc::invalid_argument, "Invalid model frequency sum");
      }
    }
    if (sum != total()) {
      throw ::dacoexec::exception(::dacoexec::errc::invalid_argument, "Invalid model frequency sum");
    }
  }

  [[nodiscard]] auto frequencies() const noexcept -> table_type const & { return frequencies_; }

  [[nodiscard]] auto cumulative() const noexcept -> table_type const & { return cumulative_; }

  [[nodiscard]] auto precision_bits() const noexcept -> unsigned { return precision_bits_; }

  [[nodiscard]] auto total() const noexcept -> std::uint32_t { return std::uint32_t{ 1 } << precision_bits_; }

private:
  table_type frequencies_;
  table_type cumulative_{};
  unsigned precision_bits_;
};

// Reserve one slot for each observed symbol, then apportion the remaining
// slots proportionally. Binary long division avoids overflowing count * slots.
template<std::size_t symbol_count>
[[nodiscard]] auto make_model(std::array<std::uint64_t, symbol_count> const &counts,
  unsigned precision = default_precision_bits) -> frequency_model<symbol_count>
{
  typename frequency_model<symbol_count>::table_type frequencies{};
  auto const status = normalize_frequencies(counts, precision, frequencies);
  if (auto const *error = status.error_if()) {
    throw ::dacoexec::exception(error->code_, "Invalid model histogram or precision");
  }
  return frequency_model<symbol_count>{ frequencies, precision };
}

}// namespace dacoexec::detail::model
#endif// DACOEXEC_MODEL_FREQUENCY_MODEL_HPP
