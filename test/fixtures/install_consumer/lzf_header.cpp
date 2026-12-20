#include <cstddef>
#include <dacoexec/lzf.hpp>
#include <vector>

[[nodiscard]] auto installed_lzf_round_trip() -> bool
{
  std::vector<std::byte> const input(18, std::byte{ 'A' });
  return dacoexec::lzf::decompress(dacoexec::lzf::compress(input), input.size()) == input;
}
