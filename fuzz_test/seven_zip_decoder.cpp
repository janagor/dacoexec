#include "../test/support/seven_zip_schedules.hpp"
#include <cstddef>
#include <cstdlib>
#include <span>

// NOLINTNEXTLINE(readability-identifier-naming) libFuzzer entry point.
extern "C" auto LLVMFuzzerTestOneInput(unsigned char const *data, std::size_t size) -> int
{
  if (!dacoexec::test::check_seven_zip_input(std::as_bytes(std::span(data, size)))) { std::abort(); }
  return 0;
}
