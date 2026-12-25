#include "../test/support/archive_schedules.hpp"
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <dacoexec/huffman_decoder.hpp>
#include <span>

extern "C" auto LLVMFuzzerTestOneInput(std::uint8_t const *data, std::size_t size) -> int
{
  if (size > dacoexec::test::schedule_limit) { return 0; }
  if (!dacoexec::test::check_archive_input<dacoexec::huffman::decoder, 4 * dacoexec::test::schedule_limit>(
        std::as_bytes(std::span(data, size)))) {
    std::abort();
  }
  return 0;
}
