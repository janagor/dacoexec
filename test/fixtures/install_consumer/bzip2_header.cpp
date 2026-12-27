#include "../decode.hpp"
#include "../encode.hpp"
#include <array>
#include <cstddef>
#include <dacoexec/bzip2/decoder.hpp>
#include <dacoexec/bzip2/encoder.hpp>
#include <vector>

[[nodiscard]] auto installed_bzip2_round_trip() -> bool
{
  std::array const input{ std::byte{ 'A' } };
  std::vector<std::byte> encoded;
  if (!encode_fixture(input, encoded, dacoexec::bzip2::encode_options{}).has_value()) { return false; }
  return decode_lz_fixture<dacoexec::bzip2::decoder>(encoded, input, { .max_output_bytes_ = input.size() });
}
