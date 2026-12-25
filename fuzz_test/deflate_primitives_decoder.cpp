#include "../test/support/deflate_fields.hpp"
#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <dacoexec/detail/deflate/decode_table.hpp>
#include <dacoexec/detail/deflate/matches.hpp>
#include <dacoexec/errc.hpp>
#include <dacoexec/result.hpp>
#include <span>

namespace {
namespace raw = dacoexec::detail::deflate;

auto malformed(dacoexec::failure const &error) -> bool
{ return error.code_ == dacoexec::errc::invalid_payload || error.code_ == dacoexec::errc::truncated_input; }

void decode(raw::alphabet kind, raw::decode_table const &tree, std::span<std::uint8_t const> payload)
{
  dacoexec::test::deflate_fields reader(std::as_bytes(payload));
  constexpr unsigned max_symbols = 4096;
  for (unsigned index = 0; index < max_symbols && !reader.empty(); ++index) {
    auto const symbol = reader.symbol(tree);
    if (auto const *error = symbol.error_if()) {
      if (!malformed(*error)) { std::abort(); }
      return;
    }
    auto const code = *symbol.value_if();
    if (kind == raw::alphabet::code_length || (kind == raw::alphabet::literal_length && code <= raw::end_of_block)) {
      continue;
    }
    auto const match = kind == raw::alphabet::distance ? reader.match(raw::distance_ranges, code)
                                                       : reader.match(raw::length_ranges, code);
    if (auto const *error = match.error_if()) {
      if (!malformed(*error)) { std::abort(); }
      return;
    }
  }
}

void exercise(std::span<std::uint8_t const> input)
{
  constexpr unsigned choices = 5;
  auto const mode = input.front() % choices;
  input = input.subspan(1);
  if (mode == 0) {
    decode(raw::alphabet::literal_length, raw::fixed_literal_table, input);
    return;
  }
  if (mode == 1) {
    decode(raw::alphabet::distance, raw::fixed_distance_table, input);
    return;
  }
  constexpr std::array kinds{ raw::alphabet::literal_length, raw::alphabet::distance, raw::alphabet::code_length };
  constexpr std::array sizes{ raw::literal_count, raw::distance_count, raw::code_length_count };
  auto const kind = kinds.at(mode - 2);
  auto const count = sizes.at(mode - 2);
  if (input.size() < count) { return; }
  std::array<unsigned, raw::literal_count> widths{};
  std::ranges::copy(input.first(count), widths.begin());
  raw::decode_table tree;
  auto const status = tree.build(kind, std::span(widths).first(count));
  if (auto const *error = status.error_if()) {
    if (!malformed(*error)) { std::abort(); }
    return;
  }
  decode(kind, tree, input.subspan(count));
}
}// namespace

// NOLINTNEXTLINE(readability-identifier-naming) Entry point required by libFuzzer.
extern "C" auto LLVMFuzzerTestOneInput(std::uint8_t const *data, std::size_t size) -> int
{
  constexpr std::size_t limit = 64U << 10U;
  if (size == 0 || size > limit) { return 0; }
  exercise({ data, size });
  return 0;
}
