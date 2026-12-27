#include "../decode.hpp"
#include "../encode.hpp"
#include <cstddef>
#include <dacoexec/ppm3/decoder.hpp>
#include <dacoexec/ppm3/encoder.hpp>
#include <span>
#include <string>
#include <vector>

[[nodiscard]] auto installed_ppm3_round_trip() -> bool
{
  std::string const input = "ababababZ";
  std::vector<std::byte> archive;
  auto const encoded =
    encode_fixture(std::as_bytes(std::span(input)), archive, dacoexec::ppm3::encode_options{ .block_size_ = 8 });
  return encoded.value_if() != nullptr && encoded.value_if()->frames_ == 2
         && decode_fixture<dacoexec::ppm3::decoder>(archive, std::as_bytes(std::span(input)));
}
