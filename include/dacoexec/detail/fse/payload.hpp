//! Two interleaved standalone FSE states. The frame supplies the decoded length.
#ifndef DACOEXEC_FSE_PAYLOAD_HPP
#define DACOEXEC_FSE_PAYLOAD_HPP

#include <algorithm>
#include <array>
#include <bit>
#include <cstddef>
#include <dacoexec/detail/fse/counts.hpp>
#include <dacoexec/detail/fse/normalize.hpp>
#include <dacoexec/detail/fse/output_table.hpp>
#include <dacoexec/detail/fse/table.hpp>
#include <dacoexec/detail/model/frequency.hpp>
#include <ranges>
#include <span>
#include <vector>

namespace dacoexec::detail::fse {
[[noreturn]] inline void invalid() { throw exception(errc::invalid_payload, "Invalid FSE payload"); }

// Empty means there is no standalone compressed candidate. The native
// adapter retains the original input as RAW for these frames.
[[nodiscard]] inline auto encode_payload(std::span<std::byte const> input) -> std::vector<std::byte>
{
  distribution freq;
  auto const ready = normalize_block(input, freq);
  if (!ready.has_value()) { invalid(); }
  if (!*ready.value_if()) { return {}; }
  encoder_table table;
  if (!table.build(freq).has_value()) { invalid(); }
  std::vector<std::byte> result;
  result.reserve(input.size());
  bit_writer writer(result);
  if (!write_counts(writer, freq).has_value()) { invalid(); }
  std::array<unsigned, lanes> states{};
  auto index = input.size();
  for (auto value : std::views::reverse(input)) {
    auto &state = states.at(--index % lanes);
    auto const next = table.encode(state, value, writer);
    if (!next.has_value()) { invalid(); }
    state = *next.value_if();
  }
  for (auto state : std::views::reverse(states)) { writer.put(state, encoder_log); }
  writer.put(1, 1);
  writer.finish();
  return result;
}

}// namespace dacoexec::detail::fse
#endif// DACOEXEC_FSE_PAYLOAD_HPP
