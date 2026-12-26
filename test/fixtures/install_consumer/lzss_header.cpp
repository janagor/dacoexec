#include "../decode.hpp"
#include <cstddef>
#include <dacoexec/lzss.hpp>
#include <dacoexec/lzss_decoder.hpp>
#include <iterator>
#include <span>
#include <string>
#include <vector>

[[nodiscard]] auto installed_lzss_round_trip() -> bool
{
  std::string const input = "ababababZ";
  std::vector<std::byte> archive;
  auto const encoded = dacoexec::lzss::compress_stream(input, std::back_inserter(archive), { .block_size_ = 8 });
  return encoded.frames_ == 2 && decode_fixture<dacoexec::lzss::decoder>(archive, std::as_bytes(std::span(input)));
}
