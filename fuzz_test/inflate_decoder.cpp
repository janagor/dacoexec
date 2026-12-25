#include "../test/support/stream_schedules.hpp"
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <dacoexec/deflate_decoder.hpp>
#include <span>

// NOLINTNEXTLINE(readability-identifier-naming) Entry point required by libFuzzer.
extern "C" auto LLVMFuzzerTestOneInput(std::uint8_t const *data, std::size_t size) -> int
{
  if (size > dacoexec::test::stream_limit) { return 0; }
  if (!dacoexec::test::check_stream<dacoexec::deflate::decoder>(std::as_bytes(std::span(data, size)))) { std::abort(); }
  return 0;
}
