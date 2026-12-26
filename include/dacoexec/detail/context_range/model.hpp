//! DCR1 uses one independent, initially uniform distribution per history.
#ifndef DACOEXEC_CONTEXT_RANGE_MODEL_HPP
#define DACOEXEC_CONTEXT_RANGE_MODEL_HPP

#include <array>
#include <cstddef>
#include <cstdint>
#include <dacoexec/detail/context_range/row.hpp>
#include <memory>
#include <optional>

namespace dacoexec::detail::context_range {
template<unsigned order> class probabilities
{
  static_assert(order == 1 || order == 2);

public:
  void encode(std::uint8_t symbol, auto &encoder)
  {
    auto &active = current();
    std::uint32_t cumulative = 0;
    for (std::size_t i = 0; i < symbol; ++i) { cumulative += active.counts_.at(i); }
    encoder.encode(cumulative, active.counts_.at(symbol), active.total_);
    update(active, symbol);
  }

  [[nodiscard]] auto decode(auto &decoder) -> std::uint8_t
  {
    auto &active = current();
    auto const slot = decoder.cumulative(active.total_);
    std::uint32_t cumulative = 0;
    std::size_t index = 0;
    while (cumulative + active.counts_.at(index) <= slot) { cumulative += active.counts_.at(index++); }
    decoder.decode(cumulative, active.counts_.at(index), active.total_);
    auto const symbol = static_cast<std::uint8_t>(index);
    update(active, symbol);
    return symbol;
  }

private:
  using rows = std::array<std::unique_ptr<row>, alphabet>;

  template<class T> static auto ensure(std::unique_ptr<T> &ptr) -> T &
  {
    if (!ptr) { ptr = std::make_unique<T>(); }
    return *ptr;
  }

  auto current() -> row &
  {
    if (!recent_) { return root_; }
    if (!older_) { return ensure(singles_.at(*recent_)); }
    return ensure(ensure(pairs_.at(*older_)).at(*recent_));
  }

  void update(row &active, std::uint8_t symbol)
  {
    active.observe(symbol);
    if constexpr (order == 2) { older_ = recent_; }
    recent_ = symbol;
  }

  row root_;
  rows singles_{};
  std::array<std::unique_ptr<rows>, alphabet> pairs_{};
  std::optional<std::uint8_t> older_;
  std::optional<std::uint8_t> recent_;
};
}// namespace dacoexec::detail::context_range
#endif// DACOEXEC_CONTEXT_RANGE_MODEL_HPP
