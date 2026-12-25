#include "../test/support/stream_cases.hpp"
#include "encode_schedules.hpp"
#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <dacoexec/deflate.hpp>
#include <span>

// NOLINTNEXTLINE(readability-identifier-naming) Entry point required by libFuzzer.
extern "C" auto LLVMFuzzerTestOneInput(std::uint8_t const *data, std::size_t size) -> int
{
  namespace fixture = dacoexec::test;
  auto const input = std::as_bytes(std::span(data, std::min(size, fixture::encode_input_limit)));
  for (auto block_size : { fixture::encode_split, fixture::encode_input_limit }) {
    auto const encoded =
      fixture::encode_schedules(input, dacoexec::deflate::encode_options{ .block_size_ = block_size });
    auto const decoded =
      dacoexec::test::valid_stream<dacoexec::deflate::decoder>(encoded, { .max_output_bytes_ = input.size() });
    if (!std::ranges::equal(input, decoded)) { std::abort(); }
  }
  return 0;
}
