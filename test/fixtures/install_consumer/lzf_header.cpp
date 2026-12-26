#include "../decode.hpp"
#include "../encode.hpp"
#include <cstddef>
#include <dacoexec/lzf.hpp>
#include <vector>

[[nodiscard]] auto installed_lzf_round_trip() -> bool
{
  std::vector<std::byte> const input(18, std::byte{ 'A' });
  std::vector<std::byte> wire;
  return encode_fixture(input, wire, dacoexec::lzf::encode_options{}).has_value()
         && decode_lz_fixture<dacoexec::lzf::decoder>(wire, input, { .expected_size_ = input.size() });
}
