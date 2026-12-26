#include "../decode.hpp"
#include <cstddef>
#include <dacoexec/lz4.hpp>
#include <vector>

[[nodiscard]] auto installed_lz4_round_trip() -> bool
{
  std::vector<std::byte> const input(18, std::byte{ 'A' });
  return decode_lz_fixture<dacoexec::lz4::decoder>(
           dacoexec::lz4::compress(input), input, { .max_output_bytes_ = input.size() })
         && decode_lz_fixture<dacoexec::lz4::block_decoder>(
           dacoexec::lz4::compress_block(input), input, { .max_output_bytes_ = input.size() });
}
