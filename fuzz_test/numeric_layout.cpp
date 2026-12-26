#include "../test/support/utility_schedules.hpp"
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <span>

// NOLINTNEXTLINE(readability-identifier-naming) Entry point required by libFuzzer.
extern "C" auto LLVMFuzzerTestOneInput(std::uint8_t const *data, std::size_t size) -> int
{
  if (!dacoexec::test::check_numeric_layout(std::as_bytes(std::span(data, size)))) { std::abort(); }
  return 0;
}
