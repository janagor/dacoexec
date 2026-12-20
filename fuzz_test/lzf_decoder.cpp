#include <cstddef>
#include <cstdint>
#include <dacoexec/detail/support/endian.hpp>
#include <dacoexec/error.hpp>
#include <dacoexec/lzf.hpp>
#include <span>

// NOLINTNEXTLINE(readability-identifier-naming) Entry point required by libFuzzer.
extern "C" auto LLVMFuzzerTestOneInput(std::uint8_t const *data, std::size_t size) -> int
{
  constexpr std::size_t limit = 64U << 10U;
  constexpr auto prefix = sizeof(std::uint16_t);
  if (size < prefix || size > limit) { return 0; }
  auto const bytes = std::as_bytes(std::span(data, size));
  auto const expected = dacoexec::detail::support::read_u16_le(bytes.first<prefix>());
  try {
    static_cast<void>(dacoexec::lzf::decompress(
      bytes.subspan(prefix), expected, { .max_input_bytes_ = limit, .max_output_bytes_ = limit }));
  } catch (dacoexec::exception const &error) {
    if (error.code() != dacoexec::errc::truncated_input && error.code() != dacoexec::errc::invalid_payload) { throw; }
  }
  return 0;
}
