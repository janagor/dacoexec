#include <cstddef>
#include <dacoexec/snappy.hpp>
#include <vector>

[[nodiscard]] auto installed_snappy_round_trip() -> bool
{
  std::vector<std::byte> const input(18, std::byte{ 'A' });
  return dacoexec::snappy::decompress(dacoexec::snappy::compress(input)) == input
         && dacoexec::snappy::decompress_block(dacoexec::snappy::compress_block(input)) == input;
}
