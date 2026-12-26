#include "../test/support/lz_cases.hpp"
#include "encode_schedules.hpp"
#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <dacoexec/lzf.hpp>
#include <span>

// NOLINTNEXTLINE(readability-identifier-naming) Entry point required by libFuzzer.
extern "C" auto LLVMFuzzerTestOneInput(std::uint8_t const *data, std::size_t size) -> int
{
  constexpr std::size_t limit = 4096;
  if (size > limit) { return 0; }
  auto const input = std::as_bytes(std::span(data, size));
  auto const wire = dacoexec::test::encode_schedules(input, dacoexec::lzf::encode_options{});
  if (!std::ranges::equal(input,
        dacoexec::test::valid_lz<dacoexec::lzf::decoder>(
          wire, { .expected_size_ = size, .max_input_bytes_ = 2 * limit, .max_output_bytes_ = limit }))) {
    std::abort();
  }
  return 0;
}
