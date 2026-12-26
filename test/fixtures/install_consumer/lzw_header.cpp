#include "../decode.hpp"
#include <cstddef>
#include <dacoexec/lzw.hpp>
#include <dacoexec/lzw_decoder.hpp>
#include <iterator>
#include <span>
#include <string>
#include <vector>

[[nodiscard]] auto installed_lzw_round_trip() -> bool
{
  std::string const input = "AAAAAAAAAAAAAAAAAAZ";
  std::vector<std::byte> archive;
  auto const encoded = dacoexec::lzw::compress_stream(input, std::back_inserter(archive), { .block_size_ = 18 });
  return encoded.frames_ == 2 && decode_fixture<dacoexec::lzw::decoder>(archive, std::as_bytes(std::span(input)));
}
