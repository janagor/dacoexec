//! Interleaved Zstandard FSE states and frame-local repeat offsets.
#ifndef DACOEXEC_DETAIL_ZSTD_SEQUENCES_HPP
#define DACOEXEC_DETAIL_ZSTD_SEQUENCES_HPP
#include <dacoexec/detail/zstd/reverse_bits.hpp>
#include <dacoexec/detail/zstd/wire.hpp>
#include <functional>

namespace dacoexec::detail::zstd {
struct table_spec
{
  std::reference_wrapper<fse::distribution const> standard_;
  unsigned log_limit_;
  std::size_t symbols_;
};

inline constexpr table_spec literal_spec{ .standard_ = literals_default,
  .log_limit_ = 9,
  .symbols_ = literal_bits.size() };
inline constexpr table_spec offset_spec{ .standard_ = offsets_default, .log_limit_ = 8, .symbols_ = max_offset + 1 };
inline constexpr table_spec match_spec{ .standard_ = matches_default, .log_limit_ = 9, .symbols_ = match_bits.size() };

struct lane
{
  static constexpr unsigned max_log = 9;
  std::array<fse::state_entry, 1U << max_log> rows_{};
  unsigned log_{};
  unsigned state_{};
  bool ready_{};

  auto load(bytes &data, std::uint64_t &start, table_spec spec, unsigned mode) noexcept -> status
  {
    if (mode == 3) { return ready_ ? status::success() : invalid(field::entropy_state); }
    ready_ = true;
    if (mode == 1) {
      if (data.empty() || first(data) >= spec.symbols_) { return invalid(field::alphabet); }
      rows_.front() = { .base_ = 0, .bits_ = 0, .symbol_ = data.front(), .initial_ = true };
      log_ = 0;
      data = data.subspan(1);
      start += octet;
      return status::success();
    }
    auto distribution = spec.standard_.get();
    auto const base = start;
    if (mode == 2) {
      auto const loaded = fse::parse_counts(data, distribution, start);
      if (auto const *error = loaded.error_if()) { return status::fail(*error); }
      data = data.subspan(*loaded.value_if());
      auto const tail = std::span(distribution.counts_).subspan(spec.symbols_);
      if (distribution.log_ > spec.log_limit_ || std::ranges::any_of(tail, [](int n) -> bool { return n != 0; })) {
        return status::fail({ errc::invalid_payload, field::normalized_counts, base });
      }
    }
    fse::transitions table;
    auto const built = table.build(distribution, base);
    if (!built.has_value()) { return built; }
    log_ = distribution.log_;
    std::ranges::copy(std::span(table.rows_).first(distribution.size()), rows_.begin());
    return status::success();
  }

  [[nodiscard]] auto symbol() const noexcept -> unsigned { return std::to_integer<unsigned>(rows_.at(state_).symbol_); }

  void next(reverse_bits &bits) noexcept
  {
    auto const &row = rows_.at(state_);
    state_ = row.base_ + bits.pop(row.bits_);
  }
};

struct offsets
{
  std::array<std::size_t, 3> recent_{ 1, 4, 8 };

  auto resolve(unsigned value, bool no_literals) noexcept -> std::size_t
  {
    auto &latest = recent_.at(0);
    auto &second = recent_.at(1);
    auto &third = recent_.at(2);
    auto distance = static_cast<std::size_t>(value);
    if (value > 3) {
      distance -= 3;
    } else {
      switch (value + static_cast<unsigned>(no_literals)) {
      case 1:
        return latest;
      case 2:
        std::swap(latest, second);
        return latest;
      case 3:
        distance = third;
        break;
      default:
        distance = latest - 1;
        break;
      }
    }
    third = second;
    second = latest;
    latest = distance;
    return distance;
  }
};

struct command
{
  std::size_t literals_{};
  std::size_t distance_{};
  std::size_t length_{};
};

struct sequences
{
  lane literals_{};
  lane offsets_{};
  lane matches_{};
  offsets recent_;
  reverse_bits bits_;
  std::size_t count_{};

  void reset() noexcept
  {
    literals_.ready_ = false;
    offsets_.ready_ = false;
    matches_.ready_ = false;
    recent_ = {};
  }

  // NOLINTBEGIN(cppcoreguidelines-avoid-magic-numbers,readability-magic-numbers) Variable length count and modes.
  auto open(bytes data, std::uint64_t base) noexcept -> status
  {
    if (data.empty()) { return invalid(field::payload_size); }
    auto const prefix = first(data);
    auto const width = 1U + static_cast<unsigned>(prefix >= 128) + static_cast<unsigned>(prefix == 255);
    if (data.size() < width) { return invalid(field::payload_size); }
    count_ = prefix;
    if (width == 3) { count_ = 0x7f00U + support::read_u16_le(data.subspan<1, 2>()); }
    if (width == 2) { count_ = ((prefix - 128) << octet) + first(data.subspan(1)); }
    data = data.subspan(width);
    if (count_ == 0) { return prefix == 0 && data.empty() ? status::success() : invalid(field::payload_size); }
    if (count_ > max_block / 3 || data.empty()) { return invalid(field::match_length); }
    auto const modes = first(data);
    if ((modes & 3U) != 0) { return invalid(field::reserved); }
    data = data.subspan(1);
    base += (std::uint64_t{ width } + 1) * octet;
    auto const lit_code = literals_.load(data, base, literal_spec, modes >> 6U);
    if (!lit_code.has_value()) { return lit_code; }
    auto const offset_code = offsets_.load(data, base, offset_spec, (modes >> 4U) & 3U);
    if (!offset_code.has_value()) { return offset_code; }
    auto const match_code = matches_.load(data, base, match_spec, (modes >> 2U) & 3U);
    if (!match_code.has_value()) { return match_code; }
    auto const opened = bits_.open(data, base);
    if (!opened.has_value()) { return opened; }
    literals_.state_ = bits_.pop(literals_.log_);
    offsets_.state_ = bits_.pop(offsets_.log_);
    matches_.state_ = bits_.pop(matches_.log_);
    return bits_.valid_ ? status::success() : invalid(field::entropy_state);
  }

  // NOLINTEND(cppcoreguidelines-avoid-magic-numbers,readability-magic-numbers)

  auto decode(command &current) noexcept -> status
  {
    auto const lit_code = literals_.symbol();
    auto const offset_code = offsets_.symbol();
    auto const match_code = matches_.symbol();
    auto const value = (1U << offset_code) + bits_.pop(offset_code);
    current.length_ = match_base.at(match_code) + bits_.pop(match_bits.at(match_code));
    current.literals_ = literal_base.at(lit_code) + bits_.pop(literal_bits.at(lit_code));
    current.distance_ = recent_.resolve(value, current.literals_ == 0);
    if (--count_ != 0) {
      literals_.next(bits_);
      matches_.next(bits_);
      offsets_.next(bits_);
      return bits_.valid_ ? status::success() : invalid(field::entropy_state);
    }
    return bits_.finish();
  }
};
}// namespace dacoexec::detail::zstd
#endif
