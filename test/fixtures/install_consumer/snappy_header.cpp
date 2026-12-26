#include "../decode.hpp"
#include <cstddef>
#include <dacoexec/snappy.hpp>
#include <vector>

[[nodiscard]] auto installed_snappy_round_trip() -> bool
{
  std::vector<std::byte> const input(18, std::byte{ 'A' });
  return decode_lz_fixture<dacoexec::snappy::decoder>(
           dacoexec::snappy::compress(input), input, { .max_output_bytes_ = input.size() })
         && decode_lz_fixture<dacoexec::snappy::block_decoder>(
           dacoexec::snappy::compress_block(input), input, { .max_output_bytes_ = input.size() });
}
