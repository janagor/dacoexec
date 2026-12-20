#include <cstddef>
#include <cstdint>
#include <dacoexec/error.hpp>
#include <dacoexec/snappy.hpp>
#include <span>

// NOLINTNEXTLINE(readability-identifier-naming) Entry point required by libFuzzer.
extern "C" auto LLVMFuzzerTestOneInput(std::uint8_t const *data, std::size_t size) -> int
{
  constexpr std::size_t limit = 64U << 10U;
  if (size > limit) { return 0; }
  try {
    static_cast<void>(dacoexec::snappy::decompress(std::span(data, size), { .max_output_bytes_ = limit }));
  } catch (dacoexec::exception const &error) {
    if (error.code() != dacoexec::errc::invalid_payload && error.code() != dacoexec::errc::truncated_input
        && error.code() != dacoexec::errc::invalid_archive && error.code() != dacoexec::errc::checksum_mismatch
        && error.code() != dacoexec::errc::unsupported_coder && error.code() != dacoexec::errc::output_limit_exceeded) {
      throw;
    }
  }
  return 0;
}
