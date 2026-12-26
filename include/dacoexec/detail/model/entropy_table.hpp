//! Shared DAC1 and DAN1 sparse normalized models.
#ifndef DACOEXEC_MODEL_ENTROPY_TABLE_HPP
#define DACOEXEC_MODEL_ENTROPY_TABLE_HPP
#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <dacoexec/detail/codec/step.hpp>
#include <dacoexec/detail/model/alphabet.hpp>
#include <dacoexec/detail/model/normalization.hpp>
#include <dacoexec/detail/support/byte.hpp>
#include <dacoexec/detail/support/endian.hpp>
#include <dacoexec/result.hpp>
#include <span>

namespace dacoexec::detail::model {
inline constexpr std::size_t entry_bytes = 1 + sizeof(std::uint16_t);
inline constexpr std::size_t prefix_bytes = entry_bytes;
inline constexpr std::size_t maximum_metadata = prefix_bytes + (alphabet_size * entry_bytes);
enum class model_layout : std::uint8_t { none, sparse, binary };
inline constexpr std::size_t binary_bytes = 2 * sizeof(std::uint16_t);

constexpr auto initial_size(model_layout layout) noexcept -> std::size_t
{
  if (layout == model_layout::sparse) { return prefix_bytes; }
  return layout == model_layout::binary ? binary_bytes : 0;
}

constexpr auto metadata_length(std::span<std::byte const, prefix_bytes> prefix, std::uint64_t start) noexcept
  -> result<std::size_t>
{
  using outcome = result<std::size_t>;
  auto const precision = std::to_integer<unsigned>(prefix.front());
  if (precision == 0 || precision > max_precision_bits) {
    return outcome::fail({ errc::invalid_frame, field::normalized_counts, start });
  }
  auto const count = support::read_u16_le(prefix.last<sizeof(std::uint16_t)>());
  if (count == 0 || count > alphabet_size) {
    return outcome::fail({ errc::invalid_frame, field::normalized_counts, start + support::bits_per_byte });
  }
  return outcome::success(prefix_bytes + (entry_bytes * count));
}

struct metadata_reader
{
  std::array<std::byte, maximum_metadata> bytes_{};
  std::size_t filled_ = 0;
  std::size_t size_ = 0;

  [[nodiscard]] auto bytes() const noexcept -> std::span<std::byte const> { return std::span(bytes_).first(filled_); }

  auto read(codec::step_io &pages, model_layout layout, std::uint64_t start) noexcept -> result<bool>
  {
    using outcome = result<bool>;
    if (filled_ == 0) { size_ = initial_size(layout); }
    // At most the fixed prefix and one bounded table.
    while (filled_ < size_) {
      if (pages.input_.empty()) { return outcome::success(false); }
      auto const count = std::min(pages.input_.size(), size_ - filled_);
      auto const part = pages.input_.first(count);
      auto const moved = pages.consume(count);
      if (auto const *error = moved.error_if()) { return outcome::fail(*error); }
      std::ranges::copy(part, std::span(bytes_).subspan(filled_).begin());
      filled_ += count;
      if (layout == model_layout::sparse && filled_ == prefix_bytes && size_ == prefix_bytes) {
        auto const length = metadata_length(bytes().first<prefix_bytes>(), start);
        if (auto const *error = length.error_if()) { return outcome::fail(*error); }
        size_ = *length.value_if();
      }
    }
    return outcome::success(true);
  }
};

struct entropy_table
{
  using slots = std::array<std::uint32_t, alphabet_size>;
  slots frequencies_{};
  slots cumulative_{};
  unsigned precision_ = 0;

  [[nodiscard]] auto total() const noexcept -> std::uint32_t { return 1U << precision_; }

  void accumulate() noexcept
  {
    std::uint32_t sum = 0;
    for (std::size_t index = 0; index < alphabet_size; ++index) {
      cumulative_.at(index) = sum;
      sum += frequencies_.at(index);
    }
  }

  // The caller supplies one complete table collected by metadata_reader.
  auto parse(std::span<std::byte const> bytes, std::uint64_t start) noexcept -> result<void>
  {
    auto const reject = [start](std::size_t offset) -> result<void> {
      return result<void>::fail(
        { errc::invalid_frame, field::normalized_counts, start + (offset * support::bits_per_byte) });
    };
    if (bytes.size() < prefix_bytes) { return reject(0); }
    auto const length = metadata_length(bytes.first<prefix_bytes>(), start);
    if (auto const *error = length.error_if()) { return result<void>::fail(*error); }
    if (*length.value_if() != bytes.size()) { return reject(1); }
    precision_ = std::to_integer<unsigned>(bytes.front());
    frequencies_.fill(0);
    unsigned previous = 0;
    auto remaining = total();
    for (auto offset = prefix_bytes; offset < bytes.size(); offset += entry_bytes) {
      auto const entry = bytes.subspan(offset).first<entry_bytes>();
      auto const symbol = std::to_integer<unsigned>(entry.front());
      if (offset != prefix_bytes && symbol <= previous) { return reject(offset); }
      auto const count = 1U + support::read_u16_le(entry.last<sizeof(std::uint16_t)>());
      if (count > remaining || remaining - count < ((bytes.size() - offset) / entry_bytes) - 1) {
        return reject(offset + 1);
      }
      remaining -= count;
      frequencies_.at(symbol) = count;
      previous = symbol;
    }
    if (remaining != 0) { return reject(0); }
    accumulate();
    return result<void>::success();
  }

  // The range or ANS engine first checks slot < total().
  [[nodiscard]] auto symbol_at(std::uint32_t slot) const noexcept -> std::uint8_t
  { return static_cast<std::uint8_t>(std::ranges::upper_bound(cumulative_, slot) - cumulative_.begin() - 1); }
};
}// namespace dacoexec::detail::model
#endif
