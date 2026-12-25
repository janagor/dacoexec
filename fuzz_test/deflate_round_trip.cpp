#include "../test/support/encode_cases.hpp"
#include "../test/support/stream_cases.hpp"
#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <dacoexec/deflate.hpp>
#include <span>

// NOLINTNEXTLINE(readability-identifier-naming) Entry point required by libFuzzer.
extern "C" auto LLVMFuzzerTestOneInput(std::uint8_t const *data, std::size_t size) -> int
{
  constexpr std::size_t input_limit = 4096;
  constexpr std::size_t split = 257;
  auto const input = std::as_bytes(std::span(data, std::min(size, input_limit)));
  for (auto block_size : { split, input_limit }) {
    auto const encoded =
      dacoexec::test::encode_bytes<dacoexec::deflate::encode_options>(input, { .block_size_ = block_size });
    auto const decoded =
      dacoexec::test::valid_stream<dacoexec::deflate::decoder>(encoded, { .max_output_bytes_ = input.size() });
    if (!std::ranges::equal(input, decoded)) { std::abort(); }
  }
  return 0;
}
