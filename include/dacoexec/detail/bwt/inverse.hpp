//! Resumable inverse cyclic Burrows-Wheeler transform.
#ifndef DACOEXEC_BWT_INVERSE_HPP
#define DACOEXEC_BWT_INVERSE_HPP
#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <dacoexec/detail/support/endian.hpp>
#include <span>

namespace dacoexec::detail::bwt {
inline constexpr std::size_t block_limit = std::size_t{ 16 } * 1024U * 1024U;
inline constexpr std::uint32_t alphabet_size = 256;

// Convert bucket sizes to insertion cursors.
inline auto cumulative_starts(std::span<std::uint32_t> buckets) noexcept -> void
{
  std::uint32_t sum = 0;
  for (auto &count : buckets) {
    auto const size = count;
    count = sum;
    sum += size;
  }
}

// Store occurrence indices as bytes. The caller's scratch can be unaligned.
class reverse_walk
{
  std::array<std::uint32_t, alphabet_size> starts_{};
  std::uint32_t row_ = 0;
  static constexpr auto width = sizeof(std::uint32_t);

public:
  [[nodiscard]] static constexpr auto valid(std::size_t size, std::uint32_t row) noexcept -> bool
  { return size <= block_limit && (size == 0 ? row == 0 : row < size); }

  // Append one occurrence for each successive last-column symbol.
  void record(std::byte symbol, std::span<std::byte, width> entry) noexcept
  {
    auto const occurrence = starts_.at(std::to_integer<std::size_t>(symbol))++;
    std::ranges::copy(support::write_u32_le(occurrence), entry.begin());
  }

  // The caller has validated the primary index and recorded the entire column.
  void begin(std::uint32_t primary) noexcept
  {
    cumulative_starts(starts_);
    row_ = primary;
  }

  // Match equal bytes in occurrence order. Periodic inputs can return to
  // the primary row early, so use the output length to end the walk.
  void
    restore(std::span<std::byte const> column, std::span<std::byte const> entries, std::span<std::byte> output) noexcept
  {
    while (!output.empty()) {
      auto const symbol = column.subspan(row_).front();
      output.back() = symbol;
      output = output.first(output.size() - 1);
      row_ = starts_.at(std::to_integer<std::size_t>(symbol))
             + support::read_u32_le(entries.subspan(row_ * width).first<width>());
    }
  }
};
}// namespace dacoexec::detail::bwt
#endif
