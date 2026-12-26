#include "../test/support/flac_schedules.hpp"
#include <cstddef>
#include <cstdlib>
#include <span>

// NOLINTNEXTLINE(readability-identifier-naming) libFuzzer entry point.
extern "C" auto LLVMFuzzerTestOneInput(unsigned char const *data, std::size_t size) -> int
{
  if (!dacoexec::test::check_flac_input(std::as_bytes(std::span(data, size)))) { std::abort(); }
  return 0;
}
