#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <dacoexec/bwt.hpp>
#include <span>
#include <vector>

// NOLINTNEXTLINE(readability-identifier-naming) Entry point required by libFuzzer.
extern "C" auto LLVMFuzzerTestOneInput(std::uint8_t const *data, std::size_t size) -> int
{
  constexpr std::size_t block_limit = 4096;
  auto const input = std::as_bytes(std::span(data, std::min(size, block_limit)));
  auto const block = dacoexec::bwt::transform(input);
  std::vector<std::byte> restored(input.size());
  std::vector<std::byte> scratch(dacoexec::bwt::workspace_size(input.size()));
  if (block.last_column_.size() != input.size()
      || !dacoexec::bwt::inverse(block.last_column_, block.primary_index_, restored, scratch).has_value()
      || !std::ranges::equal(input, restored)) {
    std::abort();
  }
  return 0;
}
