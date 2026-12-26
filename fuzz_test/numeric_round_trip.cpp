#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <dacoexec/numeric.hpp>
#include <span>
#include <vector>

namespace {
namespace numeric = dacoexec::numeric;
constexpr std::size_t byte_limit = 4096;
constexpr std::size_t word_limit = 1024;

template<class Word> auto check_words(std::span<std::byte const> input) -> void
{
  std::vector<Word> words(std::min(word_limit, input.size() / sizeof(Word)));
  auto bytes = std::as_writable_bytes(std::span(words));
  std::ranges::copy(input.first(bytes.size()), bytes.begin());
  auto const values = std::span(words);
  std::vector<Word> restored(words.size());
  std::vector<Word> first(words.size());
  if (!numeric::differences(values, first).has_value()) { std::abort(); }
  if (!numeric::inverse_differences(std::span(first), restored).has_value() || restored != words) { std::abort(); }
  std::vector<Word> second(words.size());
  if (!numeric::second_differences(values, second).has_value()) { std::abort(); }
  if (!numeric::inverse_second_differences(std::span(second), restored).has_value() || restored != words) {
    std::abort();
  }
  std::vector<Word> residuals(words.size());
  if (!numeric::xor_previous(values, residuals).has_value()) { std::abort(); }
  if (!numeric::inverse_xor_previous(std::span(residuals), restored).has_value() || restored != words) { std::abort(); }
}
}// namespace

// NOLINTNEXTLINE(readability-identifier-naming) Entry point required by libFuzzer.
extern "C" auto LLVMFuzzerTestOneInput(std::uint8_t const *data, std::size_t size) -> int
{
  auto const input = std::as_bytes(std::span(data, std::min(size, byte_limit)));
  check_words<std::uint8_t>(input);
  check_words<std::uint16_t>(input);
  check_words<std::uint32_t>(input);
  check_words<std::uint64_t>(input);
  for (std::size_t width = 1; width <= sizeof(std::uint64_t); width *= 2) {
    auto const block = input.first(input.size() - (input.size() % width));
    std::vector<std::byte> output(block.size());
    std::vector<std::byte> bytes(block.size());
    if (!numeric::byte_shuffle(block, width, bytes).has_value()) { std::abort(); }
    if (!numeric::byte_unshuffle(bytes, width, output).has_value() || !std::ranges::equal(block, output)) {
      std::abort();
    }
    std::vector<std::byte> bits(block.size());
    if (!numeric::bit_shuffle(block, width, bits).has_value()) { std::abort(); }
    if (!numeric::bit_unshuffle(bits, width, output).has_value() || !std::ranges::equal(block, output)) {
      std::abort();
    }
  }
  return 0;
}
