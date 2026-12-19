#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <dacoexec/detail/deflate/bits.hpp>
#include <dacoexec/detail/deflate/codes.hpp>
#include <dacoexec/detail/deflate/huffman.hpp>
#include <dacoexec/error.hpp>
#include <span>

namespace {
namespace raw = dacoexec::detail::deflate;

void decode(raw::alphabet kind, raw::huffman_tree const &tree, std::span<std::uint8_t const> payload)
{
  raw::bit_reader reader(payload);
  constexpr unsigned max_symbols = 4096;
  for (unsigned index = 0; index < max_symbols && !reader.empty(); ++index) {
    auto const symbol = tree.decode(reader);
    if (kind == raw::alphabet::distance) {
      static_cast<void>(raw::distances.decode(symbol, reader));
    } else if (kind == raw::alphabet::literal_length && symbol > raw::end_of_block) {
      static_cast<void>(raw::lengths.decode(symbol, reader));
    }
  }
}

void exercise(std::span<std::uint8_t const> input)
{
  constexpr unsigned choices = 5;
  auto const mode = input.front() % choices;
  input = input.subspan(1);
  if (mode == 0) {
    decode(raw::alphabet::literal_length, raw::fixed_literals, input);
    return;
  }
  if (mode == 1) {
    decode(raw::alphabet::distance, raw::fixed_distances, input);
    return;
  }
  constexpr std::array kinds{ raw::alphabet::literal_length, raw::alphabet::distance, raw::alphabet::code_length };
  constexpr std::array sizes{ raw::literal_count, raw::distance_count, raw::code_length_count };
  auto const kind = kinds.at(mode - 2);
  auto const count = sizes.at(mode - 2);
  if (input.size() < count) { return; }
  std::array<unsigned, raw::literal_count> widths{};
  std::ranges::copy(input.first(count), widths.begin());
  raw::huffman_tree const tree(kind, std::span(widths).first(count));
  decode(kind, tree, input.subspan(count));
}
}// namespace

// NOLINTNEXTLINE(readability-identifier-naming) Entry point required by libFuzzer.
extern "C" auto LLVMFuzzerTestOneInput(std::uint8_t const *data, std::size_t size) -> int
{
  constexpr std::size_t limit = 64U << 10U;
  if (size == 0 || size > limit) { return 0; }
  try {
    exercise({ data, size });
  } catch (dacoexec::exception const &error) {
    if (error.code() != dacoexec::errc::invalid_payload && error.code() != dacoexec::errc::truncated_input) { throw; }
  }
  return 0;
}
