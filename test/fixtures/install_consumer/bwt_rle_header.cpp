#include "../decode.hpp"
#include "../encode.hpp"
#include <cstddef>
#include <dacoexec/bwt_rle/decoder.hpp>
#include <dacoexec/bwt_rle/encoder.hpp>
#include <span>
#include <string>
#include <vector>

[[nodiscard]] auto installed_bwt_rle_round_trip() -> bool
{
  std::string const input = "AAAAAAAAAAAAAAAAAAZ";
  std::vector<std::byte> archive;
  auto const encoded =
    encode_fixture(std::as_bytes(std::span(input)), archive, dacoexec::bwt_rle::encode_options{ .block_size_ = 18 });
  return encoded.value_if() != nullptr && encoded.value_if()->frames_ == 2
         && decode_fixture<dacoexec::bwt_rle::decoder>(archive, std::as_bytes(std::span(input)));
}
