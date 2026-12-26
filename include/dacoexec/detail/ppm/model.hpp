//! Shared DPP1 and DPC1 context counts and exclusion-aware PPM intervals.
#ifndef DACOEXEC_PPM_MODEL_HPP
#define DACOEXEC_PPM_MODEL_HPP

#include <algorithm>
#include <array>
#include <bitset>
#include <cstddef>
#include <cstdint>
#include <dacoexec/detail/ppm/distribution.hpp>
#include <dacoexec/error.hpp>
#include <dacoexec/result.hpp>
#include <memory>
#include <optional>
#include <span>

namespace dacoexec::detail::ppm {
// Visit available suffixes longest first. A skipped row codes no interval.
[[nodiscard]] inline auto walk(std::span<context const *const> suffixes, auto consume, method policy = method::c)
  -> std::uint8_t
{
  suffix_cursor cursor;
  for (;;) {
    auto const selected = cursor.advance(suffixes, policy, 0, [&](distribution const &values) {
      return result<std::optional<std::uint8_t>>::success(consume(values));
    });
    if (auto const *error = selected.error_if()) { throw exception(error->code_, "Impossible PPM escape"); }
    if (auto symbol = *selected.value_if()) { return *symbol; }
  }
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
