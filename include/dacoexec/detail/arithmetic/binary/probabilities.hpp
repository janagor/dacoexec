//! Fixed binary probabilities for one bounded DAC1 block.
#ifndef DACOEXEC_ARITHMETIC_BINARY_PROBABILITIES_HPP
#define DACOEXEC_ARITHMETIC_BINARY_PROBABILITIES_HPP
#include <array>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <dacoexec/detail/arithmetic/binary/parameters.hpp>
#include <dacoexec/detail/codec/native_fields.hpp>
#include <dacoexec/detail/model/entropy_output.hpp>
#include <dacoexec/detail/model/entropy_table.hpp>
#include <dacoexec/detail/model/normalization.hpp>
#include <dacoexec/detail/support/byte.hpp>
#include <dacoexec/result.hpp>
#include <span>

namespace dacoexec::detail::arithmetic {
inline auto binary_probabilities(std::span<std::byte const> plain, unsigned precision = model::wire_precision) noexcept
  -> result<binary_model>
{
  using outcome = result<binary_model>;
  if (plain.size() > codec::native_max_frame) { return outcome::fail({ errc::invalid_argument, field::plain_size }); }
  std::array<std::uint64_t, 2> counts{ 1, 1 };
  for (auto value : plain) {
    auto const ones = static_cast<unsigned>(std::popcount(std::to_integer<unsigned>(value)));
    counts.front() += support::bits_per_byte - ones;
    counts.back() += ones;
  }
  std::array<std::uint32_t, 2> frequencies{};
  auto const status = model::normalize_frequencies(counts, precision, frequencies);
  if (auto const *error = status.error_if()) { return outcome::fail(*error); }
  return outcome::success({ .zero_frequency_ = frequencies.front(), .one_frequency_ = frequencies.back() });
}

inline auto binary_metadata(binary_model const &probabilities, model::entropy_output &metadata) noexcept -> result<void>
{
  if (!probabilities.valid()) { return result<void>::fail({ errc::invalid_argument, field::normalized_counts }); }
  metadata.put(0, probabilities.zero_frequency_ - 1);
  metadata.put(sizeof(std::uint16_t), probabilities.one_frequency_ - 1);
  metadata.used_ = model::binary_bytes;
  return result<void>::success();
}
}// namespace dacoexec::detail::arithmetic
#endif
