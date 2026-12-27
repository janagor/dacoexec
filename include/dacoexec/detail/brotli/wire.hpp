//! RFC 7932 sizes and code alphabets.
#ifndef DACOEXEC_DETAIL_BROTLI_WIRE_HPP
#define DACOEXEC_DETAIL_BROTLI_WIRE_HPP
#include <algorithm>
#include <array>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <dacoexec/detail/codec/low_bits.hpp>
#include <limits>
#include <span>

namespace dacoexec::brotli {
struct limits
{
  std::uint64_t max_output_bytes_ = std::numeric_limits<std::uint64_t>::max();
  std::uint64_t max_input_bytes_ = std::numeric_limits<std::uint64_t>::max();
  std::uint64_t max_metadata_bytes_ = std::numeric_limits<std::uint64_t>::max();
  std::uint64_t max_blocks_ = std::numeric_limits<std::uint64_t>::max();
  unsigned max_window_bits_ = 24;
  unsigned max_trees_ = 256;
};
}// namespace dacoexec::brotli

namespace dacoexec::detail::brotli {
using dacoexec::brotli::limits;
using bytes = std::span<std::byte const>;
using storage = std::span<std::byte>;
using status = result<void>;
using outcome = codec::step_result;

// NOLINTBEGIN(cppcoreguidelines-avoid-magic-numbers,readability-magic-numbers) RFC 7932 wire constants.
inline constexpr std::array<unsigned, 18> order{ 1, 2, 3, 4, 0, 5, 17, 6, 16, 7, 8, 9, 10, 11, 12, 13, 14, 15 };

inline constexpr unsigned octet = 8;
inline constexpr unsigned min_window = 10;
inline constexpr unsigned max_window = 24;
using reader = codec::low_bits<24>;
inline constexpr unsigned max_trees = 256;
inline constexpr unsigned literal_contexts = 64;
inline constexpr unsigned distance_contexts = 4;
inline constexpr unsigned literal_codes = 256;
inline constexpr unsigned command_codes = 704;
inline constexpr unsigned last_codes = 16;
inline constexpr unsigned implicit_limit = 128;
inline constexpr unsigned count_codes = 26;
inline constexpr unsigned direct_distance_codes = 48;
inline constexpr unsigned fields = 3;
inline constexpr unsigned literals = 0;
inline constexpr unsigned commands = 1;
inline constexpr unsigned distances = 2;

constexpr auto window(unsigned bits) noexcept -> std::size_t { return (std::size_t{ 1 } << bits) - 16; }

struct range
{
  unsigned base_;
  unsigned bits_;
};

template<std::size_t count>
constexpr auto ranges(unsigned first, std::array<unsigned, count> widths) noexcept -> std::array<range, count>
{
  std::array<range, count> result{};
  for (std::size_t i = 0; i < count; ++i) {
    result.at(i) = { .base_ = first, .bits_ = widths.at(i) };
    first += 1U << widths.at(i);
  }
  return result;
}

inline constexpr auto insert_ranges =
  ranges(0, std::array<unsigned, 24>{ 0, 0, 0, 0, 0, 0, 1, 1, 2, 2, 3, 3, 4, 4, 5, 5, 6, 7, 8, 9, 10, 12, 14, 24 });
inline constexpr auto copy_ranges =
  ranges(2, std::array<unsigned, 24>{ 0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 2, 2, 3, 3, 4, 4, 5, 5, 6, 7, 8, 9, 10, 24 });
inline constexpr auto count_ranges = ranges(1,
  std::array<unsigned,
    count_codes>{ 2, 2, 2, 2, 3, 3, 3, 3, 4, 4, 4, 4, 5, 5, 5, 5, 6, 6, 7, 8, 9, 10, 11, 12, 13, 24 });

struct lengths
{
  unsigned insert_;
  unsigned copy_;
};

inline constexpr std::array<lengths, 11> groups{ { { .insert_ = 0, .copy_ = 0 },
  { .insert_ = 0, .copy_ = 8 },
  { .insert_ = 0, .copy_ = 0 },
  { .insert_ = 0, .copy_ = 8 },
  { .insert_ = 8, .copy_ = 0 },
  { .insert_ = 8, .copy_ = 8 },
  { .insert_ = 0, .copy_ = 16 },
  { .insert_ = 16, .copy_ = 0 },
  { .insert_ = 8, .copy_ = 16 },
  { .insert_ = 16, .copy_ = 8 },
  { .insert_ = 16, .copy_ = 16 } } };

constexpr auto split(unsigned code) noexcept -> lengths
{
  auto pair = groups.at(code / 64);
  pair.insert_ += (code >> 3U) & 7U;
  pair.copy_ += code & 7U;
  return pair;
}

struct distance_code
{
  unsigned symbol_;
  unsigned extra_;
};

struct distance_parameters
{
  unsigned postfix_{};
  unsigned direct_{};

  [[nodiscard]] auto alphabet() const noexcept -> unsigned
  { return last_codes + direct_ + (direct_distance_codes << postfix_); }

  [[nodiscard]] auto bits(unsigned code) const noexcept -> unsigned
  { return code < last_codes + direct_ ? 0 : 1 + ((code - last_codes - direct_) >> (postfix_ + 1)); }

  [[nodiscard]] auto distance(distance_code encoded) const noexcept -> unsigned
  {
    auto const [code, extra] = encoded;
    auto const index = code - last_codes;
    if (index < direct_) { return index + 1; }
    auto const high = (index - direct_) >> postfix_;
    auto const low = (index - direct_) & ((1U << postfix_) - 1);
    auto const base = ((2U + (high & 1U)) << bits(code)) - 4;
    return ((base + extra) << postfix_) + low + direct_ + 1;
  }
};

struct recent
{
  std::array<unsigned, 4> history_{ 4, 11, 15, 16 };

  [[nodiscard]] auto lookup(unsigned code) const noexcept -> unsigned
  {
    if (code < 4) { return history_.at(code); }
    auto const base = history_.at(code >= 10 ? 1 : 0);
    auto const delta = 1 + (((code - 4) % 6) / 2);
    if ((code & 1U) != 0) { return base + delta; }
    return base > delta ? base - delta : 0;
  }

  void remember(unsigned distance) noexcept
  {
    for (std::size_t i = history_.size() - 1; i != 0; --i) { history_.at(i) = history_.at(i - 1); }
    history_.front() = distance;
  }
};

// NOLINTEND(cppcoreguidelines-avoid-magic-numbers,readability-magic-numbers)

// One invocation owns the page views for a single bounded transition.
struct input
{
  codec::step_io &pages_;// NOLINT(cppcoreguidelines-avoid-const-or-ref-data-members)
  reader &bits_;// NOLINT(cppcoreguidelines-avoid-const-or-ref-data-members)
  outcome result_ = outcome::success(step_status::yielded);

  [[nodiscard]] auto position() const noexcept -> std::uint64_t { return pages_.state_.progress_.bit_offset_; }

  void fail(field item, std::optional<std::uint64_t> position, errc code = errc::invalid_payload) noexcept
  { result_ = outcome::fail({ code, item, position }); }

  auto read(unsigned width, unsigned &value, field item = field::input) noexcept -> bool
  {
    auto const read = bits_.read(pages_, width, item);
    if (auto const *bad = read.error_if()) {
      result_ = outcome::fail(*bad);
      return false;
    }
    auto const &number = *read.value_if();
    if (!number) {
      result_ = outcome::success(step_status::need_input);
      return false;
    }
    value = *number;
    return true;
  }
};
}// namespace dacoexec::detail::brotli
#endif
