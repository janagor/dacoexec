#include "../decode.hpp"
#include "../encode.hpp"
#include <cstddef>
#include <dacoexec/lz78/decoder.hpp>
#include <dacoexec/lz78/encoder.hpp>
#include <span>
#include <string>
#include <vector>

[[nodiscard]] auto installed_lz78_round_trip() -> bool
{
  std::string const input = "AAAAAAAAAAAAAAAAAAZ";
  std::vector<std::byte> archive;
  auto const encoded =
    encode_fixture(std::as_bytes(std::span(input)), archive, dacoexec::lz78::encode_options{ .block_size_ = 18 });
  return encoded.value_if() != nullptr && encoded.value_if()->frames_ == 2
         && decode_fixture<dacoexec::lz78::decoder>(archive, std::as_bytes(std::span(input)));
}
