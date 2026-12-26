#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <dacoexec/bwt.hpp>
#include <dacoexec/errc.hpp>
#include <span>
#include <vector>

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
  std::vector<std::byte> output(column.size());
  std::vector<std::byte> scratch(dacoexec::bwt::workspace_size(column.size()));
  auto const status = dacoexec::bwt::inverse(column, row, output, scratch);
  if (status.has_value() != valid || (!valid && status.error_if()->code_ != dacoexec::errc::invalid_argument)) {
    std::abort();
  }
  return 0;
}
