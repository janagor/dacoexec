#include "../decode.hpp"
#include <cstddef>
#include <dacoexec/ppm.hpp>
#include <dacoexec/ppm_decoder.hpp>
#include <iterator>
#include <span>
#include <string>
#include <vector>

[[nodiscard]] auto installed_ppm_round_trip() -> bool
{
  std::string const input = "AAAAAAAAAAAAAAAAAAZ";
  std::vector<std::byte> archive;
  auto const encoded = dacoexec::ppm::compress_stream(input, std::back_inserter(archive), { .block_size_ = 18 });
  return encoded.frames_ == 2 && decode_fixture<dacoexec::ppm::decoder>(archive, std::as_bytes(std::span(input)));
}
