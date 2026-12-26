#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <dacoexec/mtf.hpp>
#include <dacoexec/views.hpp>
#include <span>
#include <vector>

// NOLINTNEXTLINE(readability-identifier-naming) Entry point required by libFuzzer.
extern "C" auto LLVMFuzzerTestOneInput(std::uint8_t const *data, std::size_t size) -> int
{
  constexpr std::size_t block_limit = 4096;
  auto const input = std::as_bytes(std::span(data, std::min(size, block_limit)));
  std::size_t const width = input.empty() ? 0 : std::to_integer<std::size_t>(input.front());
  auto const parts = dacoexec::views::blocks(width);
  if (auto const *split = parts.value_if()) {
    auto remaining = input;
    for (auto const &block : input | *split) {
      auto const count = std::min(width, remaining.size());
      if (count == 0 || !std::ranges::equal(block, remaining.first(count))) { std::abort(); }
      remaining = remaining.subspan(count);
    }
    if (!remaining.empty()) { std::abort(); }
  } else if (width != 0) {
    std::abort();
  }
  std::vector<std::byte> buffer(input.size());
  for (bool const encode : { false, true }) {
    auto first = encode ? dacoexec::mtf::encode : dacoexec::mtf::decode;
    auto last = encode ? dacoexec::mtf::decode : dacoexec::mtf::encode;
    if (!first(input, buffer).has_value() || !last(buffer, buffer).has_value() || !std::ranges::equal(input, buffer)) {
      std::abort();
    }
    if (!input.empty() && first(input, std::span(buffer).subspan(1)).has_value()) { std::abort(); }
  }
  return 0;
}
