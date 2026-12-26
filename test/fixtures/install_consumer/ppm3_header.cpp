#include "../decode.hpp"
#include <cstddef>
#include <dacoexec/ppm3.hpp>
#include <dacoexec/ppm3_decoder.hpp>
#include <iterator>
#include <span>
#include <string>
#include <vector>

[[nodiscard]] auto installed_ppm3_round_trip() -> bool
{
  std::string const input = "ababababZ";
  std::vector<std::byte> archive;
  auto const encoded = dacoexec::ppm3::compress_stream(input, std::back_inserter(archive), { .block_size_ = 8 });
  return encoded.frames_ == 2 && decode_fixture<dacoexec::ppm3::decoder>(archive, std::as_bytes(std::span(input)));
}
