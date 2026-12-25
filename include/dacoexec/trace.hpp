//! Synchronous DEFLATE-family observation. See docs/tracing.md for coordinates and lifetime.
#ifndef DACOEXEC_TRACE_HPP
#define DACOEXEC_TRACE_HPP

#include <algorithm>
#include <concepts>
#include <cstdint>
#include <dacoexec/result.hpp>
#include <optional>
#include <span>
#include <variant>

namespace dacoexec::trace {
inline constexpr unsigned revision = 1;

struct interval
{
  std::uint64_t begin_ = 0;
  std::uint64_t end_ = 0;
  constexpr auto operator==(interval const &) const noexcept -> bool = default;
};

enum class layer : std::uint8_t { stream, member, payload, block };
enum class boundary : std::uint8_t { begin, end };

struct scope
{
  layer layer_;
  boundary boundary_;
  constexpr auto operator==(scope const &) const noexcept -> bool = default;
};

enum class part : std::uint8_t {
  final_block,
  block_type,
  alignment,
  stored_length,
  stored_complement,
  end_of_block,
  padding,
  hlit,
  hdist,
  hclen,
  ordered_width,
  width_symbol,
  repeat_extra,
  method,
  window,
  flags,
  signature,
  metadata,
  extra_length,
  extra,
  name,
  comment,
  header_crc,
  adler32,
  crc32,
  member_size
};

struct field_value
{
  part part_;
  std::uint64_t value_ = 0;
  unsigned index_ = 0;//!< Symbol index for ordered widths or combined width index.
  constexpr auto operator==(field_value const &) const noexcept -> bool = default;
};

enum class alphabet : std::uint8_t { code_length, literal_length, distance };

struct table
{
  alphabet alphabet_;
  bool fixed_;
  std::span<unsigned const> widths_;//!< Borrowed for this call only. Empty for fixed tables.

  constexpr auto operator==(table const &other) const noexcept -> bool
  {
    return alphabet_ == other.alphabet_ && fixed_ == other.fixed_ && widths_.size() == other.widths_.size()
           && std::equal(widths_.begin(), widths_.end(), other.widths_.begin());
  }
};

struct symbol
{
  unsigned value_ = 0;
  interval bits_{};
  interval extra_{};
  constexpr auto operator==(symbol const &) const noexcept -> bool = default;
};

enum class operation : std::uint8_t { stored, literal, match };

struct token
{
  operation operation_;
  unsigned length_;
  symbol literal_length_{};
  symbol distance_code_{};
  unsigned distance_ = 0;
  interval source_{};//!< Logical byte dependencies, including a match's own prefix.
  constexpr auto operator==(token const &) const noexcept -> bool = default;
};

struct integrity
{
  part part_;
  std::uint32_t expected_;
  std::uint32_t computed_;

  [[nodiscard]] constexpr auto passed() const noexcept -> bool { return expected_ == computed_; }

  constexpr auto operator==(integrity const &) const noexcept -> bool = default;
};

struct end
{
  std::optional<failure> error_;
  constexpr auto operator==(end const &) const noexcept -> bool = default;
};

struct event
{
  std::uint64_t sequence_ = 0;
  std::uint64_t member_ = 0;
  std::uint64_t block_ = 0;
  interval bits_;
  interval bytes_;
  std::variant<scope, field_value, table, token, integrity, end> data_;
  constexpr auto operator==(event const &) const -> bool = default;
};
enum class control : std::uint8_t { proceed, suppress, cancel };

struct summary
{
  std::uint64_t records_ = 0;
  std::uint64_t omitted_ = 0;
  std::uint64_t first_omitted_ = 0;
  bool suppressed_ = false;
  bool cancelled_ = false;
  std::optional<failure> error_;
};

template<class Observer>
concept observer = requires(Observer &callback, event const &record) {
  { callback(record) } noexcept -> std::same_as<control>;
};
// An encoder decision is made before the first block bit is written.
enum class block_mode : std::uint8_t { stored, fixed, dynamic };
enum class reason : std::uint8_t { short_input, lowest_cost, tie_break };

struct choice
{
  std::uint64_t block_ = 0;
  interval source_{};
  std::uint64_t bit_offset_ = 0;
  bool final_ = false;
  block_mode mode_ = block_mode::fixed;
  reason reason_ = reason::short_input;
  std::optional<std::uint64_t> fixed_;
  std::optional<std::uint64_t> stored_;
  std::optional<std::uint64_t> dynamic_;
  constexpr auto operator==(choice const &) const noexcept -> bool = default;
};

template<class Observer>
concept choice_observer = requires(Observer &callback, choice const &decision) {
  { callback(decision) } noexcept -> std::same_as<control>;
};
}// namespace dacoexec::trace
#endif
