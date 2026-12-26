#include "../decode.hpp"
#include <array>
#include <cstddef>
#include <dacoexec/bzip2.hpp>
#include <dacoexec/bzip2_decoder.hpp>

[[nodiscard]] auto installed_bzip2_round_trip() -> bool
{
  std::array const input{ std::byte{ 'A' } };
  auto const encoded = dacoexec::bzip2::compress(input);
  return decode_lz_fixture<dacoexec::bzip2::decoder>(encoded, input, { .max_output_bytes_ = input.size() });
}
