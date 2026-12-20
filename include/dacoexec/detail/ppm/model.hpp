//! Shared DPP1 and DPC1 context counts and exclusion-aware PPM intervals.
#ifndef DACOEXEC_PPM_MODEL_HPP
#define DACOEXEC_PPM_MODEL_HPP

#include <algorithm>
#include <array>
#include <bitset>
#include <cstddef>
#include <cstdint>
#include <dacoexec/detail/model/frequency.hpp>
#include <dacoexec/error.hpp>
#include <memory>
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

  void observe(std::uint8_t symbol)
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
  distribution(context const *row, exclusions const &excluded, method policy = method::c)
    : row_(row), excluded_(excluded), policy_(policy)
  {
    if (row_ == nullptr) {
      total_ = static_cast<std::uint32_t>(alphabet - excluded_.count());
      if (total_ == 0) { throw exception(errc::invalid_payload, "PPM escape excludes every byte"); }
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

  [[nodiscard]] auto for_symbol(std::uint8_t symbol) const -> interval
  {
    return select([symbol](auto value, auto) -> bool { return value == symbol; });
  }

  [[nodiscard]] auto for_slot(std::uint32_t slot) const -> interval
  {
    return select([slot](auto, auto end) -> bool { return slot < end; });
  }

  void exclude_observed(exclusions &excluded) const
  {
    if (row_ == nullptr) { return; }
    for (auto i = row_->first_; i < row_->end_; ++i) {
      if (row_->counts_.at(i) != 0) { excluded.set(i); }
    }
  }

private:
  [[nodiscard]] auto weight(std::uint32_t count) const noexcept -> std::uint32_t
  { return policy_ == method::d ? (2U * count) - 1U : count; }

  [[nodiscard]] auto select(auto matches) const -> interval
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

// Visit available suffixes longest first. A skipped row codes no interval.
[[nodiscard]] inline auto walk(std::span<context const *const> suffixes, auto consume, method policy = method::c)
  -> std::uint8_t
{
  exclusions excluded;
  for (auto const *row : suffixes) {
    if (row == nullptr) { continue; }
    distribution const values(row, excluded, policy);
    if (values.total() == 0) { continue; }
    auto const symbol = consume(values);
    if (symbol.has_value()) { return *symbol; }
    values.exclude_observed(excluded);
  }
  auto const symbol = consume(distribution(nullptr, excluded));
  if (!symbol.has_value()) { throw exception(errc::invalid_payload, "Unexpected PPM escape at order -1"); }
  return *symbol;
}

// Create only the rows actually visited by this frame. Index order two
// first by the older byte and then by the most recent byte.
class probabilities
{
public:
  void encode(std::uint8_t symbol, auto &encoder, context *triple = nullptr, method policy = method::c)
  {
    static_cast<void>(process(triple, policy, [&](distribution const &values) -> auto {
      auto const part = values.for_symbol(symbol);
      encoder.encode(part.cumulative_, part.frequency_, part.total_);
      return part.symbol_;
    }));
  }

  [[nodiscard]] auto decode(auto &decoder, context *triple = nullptr, method policy = method::c) -> std::uint8_t
  {
    return process(triple, policy, [&](distribution const &values) -> auto {
      auto const part = values.for_slot(decoder.cumulative(values.total()));
      decoder.decode(part.cumulative_, part.frequency_, part.total_);
      return part.symbol_;
    });
  }

private:
  using rows = std::array<std::unique_ptr<context>, alphabet>;

  template<class T> static auto ensure(std::unique_ptr<T> &entry) -> T &
  {
    if (!entry) { entry = std::make_unique<T>(); }
    return *entry;
  }

  auto process(context *triple, method policy, auto consume) -> std::uint8_t
  {
    context *pair = nullptr;
    context *single = nullptr;
    if (older_.has_value()) {
      auto &group = ensure(pairs_.at(*older_));
      pair = &ensure(group.at(recent_));
    }
    if (has_history_) { single = &ensure(singles_.at(recent_)); }
    std::array const suffixes{ triple, pair, single, &root_ };
    auto const symbol = walk(suffixes, consume, policy);
    for (auto *row : suffixes) {
      if (row != nullptr) { row->observe(symbol); }
    }
    if (has_history_) { older_ = recent_; }
    recent_ = symbol;
    has_history_ = true;
    return symbol;
  }

  context root_;
  rows singles_{};
  std::array<std::unique_ptr<rows>, alphabet> pairs_{};
  std::optional<std::uint8_t> older_;
  std::uint8_t recent_ = 0;
  bool has_history_ = false;
};
}// namespace dacoexec::detail::ppm
#endif// DACOEXEC_PPM_MODEL_HPP
