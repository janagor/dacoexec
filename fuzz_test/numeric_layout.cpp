#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <dacoexec/error.hpp>
#include <dacoexec/numeric.hpp>
#include <initializer_list>
#include <span>

// NOLINTNEXTLINE(readability-identifier-naming) Entry point required by libFuzzer.
extern "C" auto LLVMFuzzerTestOneInput(std::uint8_t const *data, std::size_t size) -> int
{
  constexpr std::size_t limit = 64U << 10U;
  if (size == 0 || size > limit) { return 0; }

  namespace numeric = dacoexec::numeric;
  std::span const input(data, size);
  auto const width = input.front();
  auto const block = std::as_bytes(input.subspan(1));
  bool const valid =
    (width == 1 || width == 2 || width == 4 || width == sizeof(std::uint64_t)) && block.size() % width == 0;
  for (auto transform :
    { numeric::byte_shuffle, numeric::byte_unshuffle, numeric::bit_shuffle, numeric::bit_unshuffle }) {
    try {
      auto const result = transform(block, width);
      if (!valid || result.size() != block.size()) { std::abort(); }
    } catch (dacoexec::exception const &error) {
      if (valid || error.code() != dacoexec::errc::invalid_argument) { throw; }
    }
  }
  return 0;
}
