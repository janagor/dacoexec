#include <cstddef>
#include <dacoexec/lz4.hpp>
#include <vector>

[[nodiscard]] auto installed_lz4_round_trip() -> bool
{
  std::vector<std::byte> const input(18, std::byte{ 'A' });
  return dacoexec::lz4::decompress(dacoexec::lz4::compress(input)) == input
         && dacoexec::lz4::decompress_block(dacoexec::lz4::compress_block(input)) == input;
}
