#include "../test/support/lz_cases.hpp"
#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <dacoexec/snappy.hpp>
#include <span>

// NOLINTNEXTLINE(readability-identifier-naming) Entry point required by libFuzzer.
extern "C" auto LLVMFuzzerTestOneInput(std::uint8_t const *data, std::size_t size) -> int
{
  constexpr std::size_t input_limit = 4096;
  auto const input = std::as_bytes(std::span(data, std::min(size, input_limit)));
  for (bool const split : { false, true }) {
    auto const cut = split ? input.size() / 2 : input.size();
    auto encoded = dacoexec::snappy::compress(input.first(cut));
    if (split) {
      auto second = dacoexec::snappy::compress(input.subspan(cut));
      encoded.insert(encoded.end(), second.begin(), second.end());
    }
    auto const decoded =
      dacoexec::test::valid_lz<dacoexec::snappy::decoder>(encoded, { .max_output_bytes_ = input.size() });
    if (!std::ranges::equal(input, decoded)) { std::abort(); }
  }
  return 0;
}
