//! DAC1 candidates include model cost in the strict RAW comparison.
#ifndef DACOEXEC_ARITHMETIC_PAYLOAD_HPP
#define DACOEXEC_ARITHMETIC_PAYLOAD_HPP
#include <cstddef>
#include <cstdint>
#include <dacoexec/detail/arithmetic/binary/context/model.hpp>
#include <dacoexec/detail/arithmetic/binary/parameters.hpp>
#include <dacoexec/detail/arithmetic/binary/probabilities.hpp>
#include <dacoexec/detail/arithmetic/binary/writer.hpp>
#include <dacoexec/detail/arithmetic/coder.hpp>
#include <dacoexec/detail/arithmetic/input_frame.hpp>
#include <dacoexec/detail/arithmetic/range/adaptive/fenwick_model.hpp>
#include <dacoexec/detail/arithmetic/range/adaptive/model_common.hpp>
#include <dacoexec/detail/arithmetic/range/writer.hpp>
#include <dacoexec/detail/codec/native_fields.hpp>
#include <dacoexec/detail/model/entropy_output.hpp>
#include <dacoexec/detail/model/entropy_table.hpp>
#include <dacoexec/detail/support/byte.hpp>
#include <dacoexec/result.hpp>
#include <span>
#include <type_traits>
#include <utility>
#include <vector>

namespace dacoexec::detail::arithmetic {
struct packed_candidate
{
  entropy_coder coder_ = entropy_coder::static_range;
  model::entropy_output model_{};
  std::vector<std::byte> payload_;

  [[nodiscard]] auto metadata() const noexcept -> std::span<std::byte const> { return model_.bytes(); }

  static auto validate(auto const &options) noexcept -> result<void>
  {
    if (options.coder_ > entropy_coder::context_binary) {
      return result<void>::fail({ errc::unsupported_coder, field::method });
    }
    return result<void>::success();
  }

  void configure(auto const &options) noexcept { coder_ = options.coder_; }

  template<bool adaptive> auto write_range(std::span<std::byte const> plain, std::size_t capacity) -> result<void>
  {
    std::conditional_t<adaptive, fenwick_adaptive_model, model::entropy_table> probabilities;
    if constexpr (!adaptive) {
      auto const normalized = model::normalized_table(plain, probabilities);
      if (!normalized.has_value()) { return normalized; }
      model_.sparse(probabilities);
      if (metadata().size() >= capacity) { return result<void>::success(); }
      capacity -= metadata().size();
    }
    range_writer writer(std::move(payload_), capacity);
    for (auto value : plain) {
      auto const symbol = std::to_integer<std::uint8_t>(value);
      auto const interval = [&]() -> adaptive_interval {
        if constexpr (adaptive) {
          return probabilities.interval_for(symbol);
        } else {
          return { probabilities.cumulative_.at(symbol), probabilities.frequencies_.at(symbol), probabilities.total() };
        }
      }();
      auto const status = writer.encode(interval.cumulative_, interval.frequency_, interval.total_);
      if (!status.has_value()) { return status; }
      if (writer.full()) { break; }
      if constexpr (adaptive) { probabilities.update(symbol); }
    }
    return writer.finish(payload_);
  }

  template<bool contextual> auto write_binary(std::span<std::byte const> plain, std::size_t capacity) -> result<void>
  {
    std::conditional_t<contextual, context_model, binary_model> probabilities;
    if constexpr (!contextual) {
      auto const fixed = binary_probabilities(plain);
      if (auto const *error = fixed.error_if()) { return result<void>::fail(*error); }
      probabilities = *fixed.value_if();
      auto const serialized = binary_metadata(probabilities, model_);
      if (!serialized.has_value()) { return serialized; }
      if (metadata().size() >= capacity) { return result<void>::success(); }
      capacity -= metadata().size();
    }
    binary_writer writer(std::move(payload_), capacity);
    for (auto value : plain) {
      for (auto remaining = support::bits_per_byte; remaining != 0; --remaining) {
        auto const bit = (std::to_integer<unsigned>(value) & (1U << (remaining - 1U))) != 0;
        auto const &current = [&]() -> binary_model const & {
          if constexpr (contextual) {
            return probabilities.probabilities();
          } else {
            return probabilities;
          }
        }();
        auto const status = writer.encode(bit, current);
        if (!status.has_value()) { return status; }
        if constexpr (contextual) { probabilities.update(bit); }
      }
      if (writer.full()) { break; }
    }
    return writer.finish(payload_);
  }

  auto pack(std::span<std::byte const> plain, std::size_t capacity) -> result<void>
  {
    model_.used_ = 0;
    payload_.clear();
    if (plain.size() > codec::native_max_frame) {
      return result<void>::fail({ errc::invalid_argument, field::plain_size });
    }
    switch (coder_) {
    case entropy_coder::static_range:
      return write_range<false>(plain, capacity);
    case entropy_coder::adaptive_range:
      return write_range<true>(plain, capacity);
    case entropy_coder::binary:
      return write_binary<false>(plain, capacity);
    case entropy_coder::context_binary:
      return write_binary<true>(plain, capacity);
    }
    return result<void>::fail({ errc::unsupported_coder, field::method });
  }

  auto build(std::span<std::byte const> plain) -> result<native_kind>
  {
    using outcome = result<native_kind>;
    if (plain.empty()) { return outcome::fail({ errc::invalid_argument, field::plain_size }); }
    auto const checked = validate(*this);
    if (auto const *error = checked.error_if()) { return outcome::fail(*error); }
    auto const index = static_cast<std::size_t>(coder_);
    auto const kind = static_cast<native_kind>(index + 1);
    auto const overhead =
      kind == native_kind::compressed ? model::prefix_bytes + model::entry_bytes : model::initial_size(layout(kind));
    if (plain.size() <= minima.at(index) + overhead) {
      model_.used_ = 0;
      payload_.clear();
      return outcome::success(native_kind::raw);
    }
    auto const status = pack(plain, plain.size());
    if (auto const *error = status.error_if()) { return outcome::fail(*error); }
    return outcome::success(metadata().size() + payload_.size() < plain.size() ? kind : native_kind::raw);
  }
};
}// namespace dacoexec::detail::arithmetic
#endif
