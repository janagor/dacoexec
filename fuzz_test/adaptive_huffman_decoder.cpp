#include "error_policy.hpp"
#include <cstddef>
#include <cstdint>
#include <dacoexec/adaptive_huffman.hpp>
#include <dacoexec/error.hpp>
#include <span>

// NOLINTNEXTLINE(readability-identifier-naming) Entry point required by libFuzzer.
extern "C" auto LLVMFuzzerTestOneInput(std::uint8_t const *data, std::size_t size) -> int
{
  constexpr std::size_t limit = 64U << 10U;
  if (size > limit) { return 0; }
  auto const bytes = std::as_bytes(std::span(data, size));
  try {
    static_cast<void>(
      dacoexec::adaptive_huffman::decompress(bytes, { .max_frame_size_ = limit, .max_output_bytes_ = limit }));
  } catch (dacoexec::exception const &error) {
    if (!dacoexec::fuzz::expected_archive_error(error.code())) { throw; }
  }
  return 0;
}
