#include "../decode.hpp"
#include <cstddef>
#include <dacoexec/bwt_rle.hpp>
#include <dacoexec/bwt_rle_decoder.hpp>
#include <iterator>
#include <span>
#include <string>
#include <vector>

[[nodiscard]] auto installed_bwt_rle_round_trip() -> bool
{
  std::string const input = "AAAAAAAAAAAAAAAAAAZ";
  std::vector<std::byte> archive;
  auto const encoded = dacoexec::bwt_rle::compress_stream(input, std::back_inserter(archive), { .block_size_ = 18 });
  return encoded.frames_ == 2 && decode_fixture<dacoexec::bwt_rle::decoder>(archive, std::as_bytes(std::span(input)));
}
