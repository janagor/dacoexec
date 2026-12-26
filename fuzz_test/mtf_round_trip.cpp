#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <dacoexec/mtf.hpp>
#include <span>
#include <vector>

// NOLINTNEXTLINE(readability-identifier-naming) Entry point required by libFuzzer.
extern "C" auto LLVMFuzzerTestOneInput(std::uint8_t const *data, std::size_t size) -> int
{
  constexpr std::size_t block_limit = 4096;
  auto const input = std::as_bytes(std::span(data, std::min(size, block_limit)));
  auto buffer = dacoexec::mtf::encode(input);
  if (!dacoexec::mtf::decode(buffer, buffer).has_value() || !std::ranges::equal(input, buffer)) { std::abort(); }
  if (!dacoexec::mtf::decode(input, buffer).has_value() || !std::ranges::equal(input, dacoexec::mtf::encode(buffer))) {
    std::abort();
  }
  return 0;
}
