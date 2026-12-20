#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <dacoexec/lz4.hpp>
#include <span>

// NOLINTNEXTLINE(readability-identifier-naming) Entry point required by libFuzzer.
extern "C" auto LLVMFuzzerTestOneInput(std::uint8_t const *data, std::size_t size) -> int
{
  constexpr std::size_t limit = 4096;
  if (size > limit) { return 0; }
  auto const input = std::as_bytes(std::span(data, size));
  auto const wire = dacoexec::lz4::compress_block(input, limit);
  if (!std::ranges::equal(
        input, dacoexec::lz4::decompress_block(wire, { .max_input_bytes_ = 2 * limit, .max_output_bytes_ = limit }))) {
    std::abort();
  }
  return 0;
}
