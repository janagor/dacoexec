#include "../decode.hpp"
#include "../encode.hpp"
#include <cstddef>
#include <dacoexec/fse/decoder.hpp>
#include <dacoexec/fse/encoder.hpp>
#include <span>
#include <string>
#include <vector>

[[nodiscard]] auto installed_fse_round_trip() -> bool
{
  std::string const input = "ABABABABABABABABABZ";
  std::vector<std::byte> archive;
  auto const encoded =
    encode_fixture(std::as_bytes(std::span(input)), archive, dacoexec::fse::encode_options{ .block_size_ = 18 });
  return encoded.value_if() != nullptr && encoded.value_if()->frames_ == 2
         && decode_fixture<dacoexec::fse::decoder>(archive, std::as_bytes(std::span(input)));
}
