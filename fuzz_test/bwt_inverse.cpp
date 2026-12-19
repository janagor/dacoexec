#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <dacoexec/bwt.hpp>
#include <dacoexec/error.hpp>
#include <span>

// NOLINTNEXTLINE(readability-identifier-naming) Entry point required by libFuzzer.
extern "C" auto LLVMFuzzerTestOneInput(std::uint8_t const *data, std::size_t size) -> int
{
  constexpr std::size_t limit = 64U << 10U;
  constexpr std::size_t header = sizeof(std::uint32_t);
  if (size > limit || size < header) { return 0; }

  // Harness-only little-endian primary row followed by an arbitrary last column.
  std::span const input(data, size);
  std::uint32_t row = 0;
  unsigned shift = 0;
  constexpr unsigned byte_bits = 8;
  for (auto octet : input.first(header)) {
    row |= static_cast<std::uint32_t>(octet) << shift;
    shift += byte_bits;
  }
  auto const column = std::as_bytes(input.subspan(header));
  bool const valid = row == 0 || row < column.size();
  try {
    auto const output = dacoexec::bwt::inverse(column, row);
    if (!valid || output.size() != column.size()) { std::abort(); }
  } catch (dacoexec::exception const &error) {
    if (valid || error.code() != dacoexec::errc::invalid_argument) { throw; }
  }
  return 0;
}
