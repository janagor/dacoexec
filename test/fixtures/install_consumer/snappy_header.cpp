#include "../decode.hpp"
#include "../encode.hpp"
#include <cstddef>
#include <dacoexec/snappy.hpp>
#include <vector>

[[nodiscard]] auto installed_snappy_round_trip() -> bool
{
  std::vector<std::byte> const input(18, std::byte{ 'A' });
  std::vector<std::byte> wire;
  if (!encode_fixture(input, wire, dacoexec::snappy::encode_options{}).has_value()
      || !decode_lz_fixture<dacoexec::snappy::decoder>(wire, input, { .max_output_bytes_ = input.size() })) {
    return false;
  }
  wire.clear();
  return encode_fixture(input, wire, dacoexec::snappy::block_encode_options{}).has_value()
         && decode_lz_fixture<dacoexec::snappy::block_decoder>(wire, input, { .max_output_bytes_ = input.size() });
}
