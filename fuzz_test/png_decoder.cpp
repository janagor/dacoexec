#include "../test/support/png_schedules.hpp"
#include <cstddef>
#include <cstdlib>
#include <span>

extern "C" auto LLVMFuzzerTestOneInput(unsigned char const *data, std::size_t size) -> int
{
  if (!dacoexec::test::check_png_input(std::as_bytes(std::span(data, size)))) { std::abort(); }
  return 0;
}
