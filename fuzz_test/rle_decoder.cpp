#include "../test/support/rle_schedules.hpp"
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <span>

extern "C" auto LLVMFuzzerTestOneInput(std::uint8_t const *data, std::size_t size) -> int
{
  if (size > dacoexec::test::schedule_limit) { return 0; }
  if (!dacoexec::test::check_rle_input(std::as_bytes(std::span(data, size)))) { std::abort(); }
  return 0;
}
