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
  std::vector<std::byte> buffer(input.size());
  for (bool encode : { false, true }) {
    auto first = encode ? dacoexec::mtf::encode : dacoexec::mtf::decode;
    auto last = encode ? dacoexec::mtf::decode : dacoexec::mtf::encode;
    if (!first(input, buffer).has_value() || !last(buffer, buffer).has_value() || !std::ranges::equal(input, buffer)) {
      std::abort();
    }
    if (!input.empty() && first(input, std::span(buffer).subspan(1)).has_value()) { std::abort(); }
  }
  return 0;
}
