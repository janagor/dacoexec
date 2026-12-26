#include "../test/support/archive_schedules.hpp"
#include "../test/support/lz_schedules.hpp"
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <span>

// NOLINTNEXTLINE(readability-identifier-naming) Entry point required by libFuzzer.
extern "C" auto LLVMFuzzerTestOneInput(std::uint8_t const *data, std::size_t size) -> int
{
  if (size <= dacoexec::test::schedule_limit && !dacoexec::test::check_bzip2(std::as_bytes(std::span(data, size)))) {
    std::abort();
  }
  return 0;
}
