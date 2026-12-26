#include <cstddef>
#include <dacoexec/bit.hpp>
#include <iterator>
#include <vector>

[[nodiscard]] auto installed_bit_round_trip() -> bool
{
  std::vector<std::byte> bytes;
  dacoexec::bit_writer writer{ std::back_inserter(bytes) };
  if (!writer.write_bit(true).has_value()) { return false; }
  auto const end = writer.finish();
  if (!end.has_value()) { return false; }
  auto const padding = *end.value_if();
  dacoexec::bit_reader reader;
  if (!reader.reset(bytes, bytes.size() * 8 - padding).has_value()) { return false; }
  auto const first = reader.read_bit();
  return first.has_value() && *first.value_if() && reader.remaining_bits() == 0;
}
