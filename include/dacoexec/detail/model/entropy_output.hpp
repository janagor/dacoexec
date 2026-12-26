//! DAC1 and DAN1 metadata are separate from the byte payload.
#ifndef DACOEXEC_MODEL_ENTROPY_OUTPUT_HPP
#define DACOEXEC_MODEL_ENTROPY_OUTPUT_HPP
#include <array>
#include <cstddef>
#include <cstdint>
#include <dacoexec/detail/model/alphabet.hpp>
#include <dacoexec/detail/model/entropy_table.hpp>
#include <dacoexec/detail/model/normalization.hpp>
#include <dacoexec/detail/support/endian.hpp>
#include <dacoexec/result.hpp>
#include <span>

namespace dacoexec::detail::model {
inline constexpr unsigned wire_precision = 12;

inline auto normalized_table(std::span<std::byte const> plain,
  entropy_table &table,
  unsigned precision = wire_precision) noexcept -> result<void>
{
  frequency_table counts{};
  for (auto value : plain) { ++counts.at(std::to_integer<std::uint8_t>(value)); }
  auto const status = normalize_frequencies(counts, precision, table.frequencies_);
  if (!status.has_value()) { return status; }
  table.precision_ = precision;
  table.accumulate();
  return result<void>::success();
}

struct entropy_output
{
  std::array<std::byte, maximum_metadata> storage_{};
  std::size_t used_ = 0;

  [[nodiscard]] auto bytes() const noexcept -> std::span<std::byte const> { return std::span(storage_).first(used_); }

  // NOLINTNEXTLINE(bugprone-easily-swappable-parameters) Little-endian storage at a byte offset.
  void put(std::size_t index, std::uint32_t value) noexcept
  {
    auto const bytes = support::write_u16_le(static_cast<std::uint16_t>(value));
    storage_.at(index) = bytes.front();
    storage_.at(index + 1) = bytes.back();
  }

  // Normalized frequencies are in [0,65536]. Encode only present entries.
  void sparse(entropy_table const &table) noexcept
  {
    storage_.front() = static_cast<std::byte>(table.precision_);
    used_ = prefix_bytes;
    std::uint32_t count = 0;
    for (std::size_t symbol = 0; symbol < alphabet_size; ++symbol) {
      auto const frequency = table.frequencies_.at(symbol);
      if (frequency == 0) { continue; }
      storage_.at(used_++) = static_cast<std::byte>(symbol);
      put(used_, frequency - 1);
      used_ += sizeof(std::uint16_t);
      ++count;
    }
    put(1, count);
  }
};
}// namespace dacoexec::detail::model
#endif
