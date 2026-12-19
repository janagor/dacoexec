#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <dacoexec/mtf.hpp>
#include <span>

// NOLINTNEXTLINE(readability-identifier-naming) Entry point required by libFuzzer.
extern "C" auto LLVMFuzzerTestOneInput(std::uint8_t const *data, std::size_t size) -> int
{
  constexpr std::size_t block_limit = 4096;
  auto const input = std::as_bytes(std::span(data, std::min(size, block_limit)));
  if (!std::ranges::equal(input, dacoexec::mtf::decode(dacoexec::mtf::encode(input)))) { std::abort(); }
  // Every byte sequence is also a valid stream of ranks.
  if (!std::ranges::equal(input, dacoexec::mtf::encode(dacoexec::mtf::decode(input)))) { std::abort(); }
  return 0;
}
