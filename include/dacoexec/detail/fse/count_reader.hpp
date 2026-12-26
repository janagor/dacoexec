//! Checked, little-bit-first standalone normalized counts.
#ifndef DACOEXEC_FSE_COUNT_READER_HPP
#define DACOEXEC_FSE_COUNT_READER_HPP
#include <array>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <dacoexec/detail/codec/count.hpp>
#include <dacoexec/detail/model/alphabet.hpp>
#include <dacoexec/result.hpp>
#include <optional>
#include <span>

namespace dacoexec::detail::fse {
inline constexpr unsigned min_log = 5;
inline constexpr unsigned max_log = 12;
inline constexpr unsigned encoder_log = 10;
inline constexpr unsigned octet = 8;
inline constexpr unsigned log_bits = 4;
inline constexpr unsigned run_group = 3;

[[nodiscard]] inline auto read_field(std::size_t offset, std::span<std::byte const> input, unsigned width) noexcept
  -> std::optional<unsigned>
{
  if (width > max_log + 1) { return std::nullopt; }
  if (width == 0) { return 0; }
  auto const skip = static_cast<unsigned>(offset % octet);
  auto const start = offset / octet;
  auto const size = (skip + width + octet - 1) / octet;
  if (start > input.size() || size > input.size() - start) { return std::nullopt; }
  unsigned bits = 0;
  unsigned shift = 0;
  for (auto value : input.subspan(start, size)) {
    bits |= std::to_integer<unsigned>(value) << shift;
    shift += octet;
  }
  return (bits >> skip) & ((1U << width) - 1);
}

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

// Advance to the next nonzero symbol, accounting for repeated groups of three.
[[nodiscard]] inline auto skip_zeros(std::size_t symbol, auto &read, std::uint64_t const &position) noexcept
  -> result<std::size_t>
{
  using outcome = result<std::size_t>;
  for (;;) {
    auto const start = position;
    auto const run = read(2);
    if (!run) { return outcome::fail({ errc::invalid_payload, field::normalized_counts, position }); }
    symbol += *run;
    if (symbol >= model::alphabet_size) {
      return outcome::fail({ errc::invalid_payload, field::normalized_counts, start });
    }
    if (*run != run_group) { return outcome::success(symbol); }
  }
}

[[nodiscard]] inline auto read_count(auto &read, unsigned remaining) noexcept -> std::optional<unsigned>
{
  count_code const code(remaining);
  auto value = read(code.width_);
  if (!value || *value < code.cutoff_) { return value; }
  auto const high = read(1);
  if (!high) { return std::nullopt; }
  if (*high != 0) { *value += code.threshold_ - code.cutoff_; }
  return value;
}

// Return the byte length of the count section. An incomplete field
// reports the first missing bit even if its first bits are available.
[[nodiscard]] inline auto parse_counts(std::span<std::byte const> input,
  distribution &freq,
  std::uint64_t &position) noexcept -> result<std::size_t>
{
  using outcome = result<std::size_t>;
  auto const begin = position;
  auto end = begin;
  auto const checked = codec::advance_bytes_as_bits(end, input.size());
  if (auto const *error = checked.error_if()) { return outcome::fail(*error); }
  auto const reject = [](std::uint64_t bit) -> outcome {
    return outcome::fail({ errc::invalid_payload, field::normalized_counts, bit });
  };
  std::size_t offset = 0;
  auto const read = [&](unsigned width) -> std::optional<unsigned> {
    auto const value = read_field(offset, input, width);
    if (value) {
      position += width;
      offset += width;
    } else {
      position = end;
    }
    return value;
  };
  auto const log = read(log_bits);
  if (!log) { return reject(end); }
  freq = distribution{ .log_ = min_log + *log };
  auto remaining = freq.size();
  if (remaining == 0) { return reject(begin); }
  std::size_t symbol = 0;
  while (remaining != 0) {
    if (symbol >= freq.counts_.size()) { return reject(position); }
    auto const value = read_count(read, remaining);
    if (!value) { return reject(end); }
    freq.counts_.at(symbol++) = static_cast<int>(*value) - 1;
    auto const slots = *value == 0 ? 1U : *value - 1;
    if (slots > remaining) { return reject(begin); }
    remaining -= slots;
    if (slots == 0) {
      auto const next = skip_zeros(symbol, read, position);
      if (auto const *error = next.error_if()) { return outcome::fail(*error); }
      symbol = *next.value_if();
    }
  }
  if (!freq.valid()) { return reject(begin); }
  auto const bytes = (offset + octet - 1) / octet;
  position = begin + (bytes * octet);
  return outcome::success(bytes);
}
}// namespace dacoexec::detail::fse
#endif
