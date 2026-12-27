#include "../decode.hpp"
#include "../encode.hpp"
#include <cstddef>
#include <dacoexec/lzw/decoder.hpp>
#include <dacoexec/lzw/encoder.hpp>
#include <span>
#include <string>
#include <vector>

[[nodiscard]] auto installed_lzw_round_trip() -> bool
{
  std::string const input = "AAAAAAAAAAAAAAAAAAZ";
  std::vector<std::byte> archive;
  auto const encoded =
    encode_fixture(std::as_bytes(std::span(input)), archive, dacoexec::lzw::encode_options{ .block_size_ = 18 });
  return encoded.value_if() != nullptr && encoded.value_if()->frames_ == 2
         && decode_fixture<dacoexec::lzw::decoder>(archive, std::as_bytes(std::span(input)));
}
