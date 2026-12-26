#include "../decode.hpp"
#include <cstddef>
#include <dacoexec/lz78.hpp>
#include <dacoexec/lz78_decoder.hpp>
#include <iterator>
#include <span>
#include <string>
#include <vector>

[[nodiscard]] auto installed_lz78_round_trip() -> bool
{
  std::string const input = "AAAAAAAAAAAAAAAAAAZ";
  std::vector<std::byte> archive;
  auto const encoded = dacoexec::lz78::compress_stream(input, std::back_inserter(archive), { .block_size_ = 18 });
  return encoded.frames_ == 2 && decode_fixture<dacoexec::lz78::decoder>(archive, std::as_bytes(std::span(input)));
}
