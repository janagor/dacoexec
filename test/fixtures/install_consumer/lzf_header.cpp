#include "../decode.hpp"
#include <cstddef>
#include <dacoexec/lzf.hpp>
#include <vector>

[[nodiscard]] auto installed_lzf_round_trip() -> bool
{
  std::vector<std::byte> const input(18, std::byte{ 'A' });
  return decode_lz_fixture<dacoexec::lzf::decoder>(
    dacoexec::lzf::compress(input), input, { .expected_size_ = input.size() });
}
