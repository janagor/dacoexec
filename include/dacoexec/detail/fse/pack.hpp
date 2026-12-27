//! Two interleaved standalone FSE states, capped at the RAW size tie.
#ifndef DACOEXEC_FSE_PACK_HPP
#define DACOEXEC_FSE_PACK_HPP

#include <algorithm>
#include <array>
#include <cstddef>
#include <dacoexec/detail/codec/native_fields.hpp>
#include <dacoexec/detail/fse/counts.hpp>
#include <dacoexec/detail/fse/distribution.hpp>
#include <dacoexec/detail/fse/normalize.hpp>
#include <dacoexec/detail/fse/output_table.hpp>
#include <dacoexec/detail/fse/table.hpp>
#include <dacoexec/result.hpp>
#include <ranges>
#include <span>
#include <vector>

namespace dacoexec::detail::fse {
struct candidate
{
  std::vector<std::byte> payload_;

  [[nodiscard]] static auto metadata() noexcept -> std::span<std::byte const> { return {}; }

  auto pack(std::span<std::byte const> input, std::size_t capacity) -> result<void>
  {
    payload_.clear();
    distribution freq;
    auto const ready = normalize_block(input, freq);
    if (auto const *error = ready.error_if()) { return result<void>::fail(*error); }
    if (!*ready.value_if()) { return result<void>::success(); }
    encoder_table table;
    auto const prepared = table.build(freq);
    if (!prepared.has_value()) { return prepared; }
    payload_.reserve(std::min(input.size(), capacity));
    bit_writer writer(payload_, capacity);
    auto const header = write_counts(writer, freq);
    if (!header.has_value()) { return header; }

    std::array<unsigned, lanes> states{};
    auto index = input.size();
    for (auto value : std::views::reverse(input)) {
      if (writer.full()) { return result<void>::success(); }
      auto &state = states.at(--index % lanes);
      auto const next = table.encode(state, value, writer);
      if (auto const *error = next.error_if()) { return result<void>::fail(*error); }
      state = *next.value_if();
    }
    for (auto state : std::views::reverse(states)) { writer.put(state, encoder_log); }
    writer.put(1, 1);
    writer.finish();
    return result<void>::success();
  }

  auto build(std::span<std::byte const> input) -> result<codec::native_kind>
  {
    using outcome = result<codec::native_kind>;
    if (input.empty()) { return outcome::fail({ errc::invalid_argument, field::plain_size }); }
    auto const status = pack(input, input.size());
    if (auto const *error = status.error_if()) { return outcome::fail(*error); }
    return outcome::success(
      payload_.empty() || payload_.size() == input.size() ? codec::native_kind::raw : codec::native_kind::compressed);
  }
};
}// namespace dacoexec::detail::fse
#endif
