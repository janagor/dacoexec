//! Shared DPP1 and DPC1 context counts and exclusion-aware PPM intervals.
#ifndef DACOEXEC_PPM_DISTRIBUTION_HPP
#define DACOEXEC_PPM_DISTRIBUTION_HPP

#include <algorithm>
#include <array>
#include <bitset>
#include <cstddef>
#include <cstdint>
#include <dacoexec/detail/model/alphabet.hpp>
#include <dacoexec/result.hpp>
#include <optional>
#include <span>

namespace dacoexec::detail::ppm {
inline constexpr auto alphabet = ::dacoexec::detail::model::alphabet_size;
inline constexpr std::uint32_t threshold = 32768;
using exclusions = std::bitset<alphabet>;

enum class method : std::uint8_t { c, d };

struct context
{
  std::array<std::uint16_t, alphabet> counts_{};
  std::uint32_t sum_ = 0;
  std::uint32_t distinct_ = 0;
  // Limit scans in sparse contexts, especially runs of one symbol.
  std::size_t first_ = alphabet;
  std::size_t end_ = 0;

  void observe(std::uint8_t symbol) noexcept
  {
    auto &count = counts_.at(symbol);
    if (count == 0) {
      ++distinct_;
      first_ = std::min(first_, std::size_t{ symbol });
      end_ = std::max(end_, std::size_t{ symbol } + 1);
    }
    ++count;
    if (++sum_ > threshold) {
      sum_ = 0;
      for (auto &value : counts_) {
        value = static_cast<std::uint16_t>((value + 1U) / 2U);
        sum_ += value;
      }
    }
  }
};

struct interval
{
  std::optional<std::uint8_t> symbol_;// ESC has no byte value.
  std::uint32_t cumulative_ = 0;
  std::uint32_t frequency_ = 0;
  std::uint32_t total_ = 0;
};

// A null context denotes order -1, with no ESC and unit weight per eligible byte.
class distribution
{
public:
  distribution(context const *row, exclusions const &excluded, method policy = method::c) noexcept
    : row_(row), excluded_(excluded), policy_(policy)
  {
    if (row_ == nullptr) {
      total_ = static_cast<std::uint32_t>(alphabet - excluded_.count());
    } else if (excluded_.none()) {
      total_ = policy_ == method::d ? 2U * row_->sum_ : row_->sum_ + row_->distinct_;
    } else {
      for (auto i = row_->first_; i < row_->end_; ++i) {
        auto const count = row_->counts_.at(i);
        if (count != 0 && !excluded_.test(i)) { total_ += weight(count) + 1U; }
      }
    }
  }

  [[nodiscard]] auto total() const noexcept -> std::uint32_t { return total_; }

  [[nodiscard]] auto for_symbol(std::uint8_t symbol) const noexcept -> interval
  {
    return select([symbol](auto value, auto) -> bool { return value == symbol; });
  }

  [[nodiscard]] auto for_slot(std::uint32_t slot) const noexcept -> interval
  {
    return select([slot](auto, auto end) -> bool { return slot < end; });
  }

  void exclude_observed(exclusions &excluded) const noexcept
  {
    if (row_ == nullptr) { return; }
    for (auto i = row_->first_; i < row_->end_; ++i) {
      if (row_->counts_.at(i) != 0) { excluded.set(i); }
    }
  }

private:
  [[nodiscard]] auto weight(std::uint32_t count) const noexcept -> std::uint32_t
  { return policy_ == method::d ? (2U * count) - 1U : count; }

  [[nodiscard]] auto select(auto matches) const noexcept -> interval
  {
    std::uint32_t cumulative = 0;
    auto const end = row_ != nullptr ? row_->end_ : alphabet;
    for (auto i = row_ != nullptr ? row_->first_ : 0; i < end; ++i) {
      auto const count = row_ != nullptr ? std::uint32_t{ row_->counts_.at(i) } : 1U;
      if (count == 0 || excluded_.test(i)) { continue; }
      auto const frequency = weight(count);
      if (matches(i, cumulative + frequency)) {
        return {
          .symbol_ = static_cast<std::uint8_t>(i), .cumulative_ = cumulative, .frequency_ = frequency, .total_ = total_
        };
      }
      cumulative += frequency;
    }
    return { .symbol_ = std::nullopt, .cumulative_ = cumulative, .frequency_ = total_ - cumulative, .total_ = total_ };
  }

  context const *row_;
  exclusions excluded_;
  method policy_;
  std::uint32_t total_ = 0;
};

//! Resume an exclusion-aware suffix search after an ESC interval.
class suffix_cursor
{
  exclusions excluded_{};
  std::size_t next_ = 0;

public:
  template<class Consume>
  auto advance(std::span<context const *const> suffixes, method policy, std::uint64_t position, Consume consume)
    -> result<std::optional<std::uint8_t>>
  {
    using outcome = result<std::optional<std::uint8_t>>;
    while (next_ < suffixes.size()) {
      auto const *row = suffixes.subspan(next_++).front();
      if (row == nullptr) { continue; }
      distribution const values(row, excluded_, policy);
      if (values.total() == 0) { continue; }
      auto const selected = consume(values);
      if (!selected.has_value()) { return selected; }
      if (!*selected.value_if()) {
        values.exclude_observed(excluded_);
        return selected;
      }
      *this = {};
      return selected;
    }
    distribution const last(nullptr, excluded_);
    if (last.total() == 0) { return outcome::fail({ errc::invalid_payload, field::body, position }); }
    auto const selected = consume(last);
    if (!selected.has_value()) { return selected; }
    if (!*selected.value_if()) { return outcome::fail({ errc::invalid_payload, field::body, position }); }
    *this = {};
    return selected;
  }
};
}// namespace dacoexec::detail::ppm
#endif
