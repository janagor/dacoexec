#include "../decode.hpp"
#include <cstddef>
#include <dacoexec/fse.hpp>
#include <dacoexec/fse_decoder.hpp>
#include <iterator>
#include <span>
#include <string>
#include <vector>

[[nodiscard]] auto installed_fse_round_trip() -> bool
{
  std::string const input = "ABABABABABABABABABZ";
  std::vector<std::byte> archive;
  auto const encoded = dacoexec::fse::compress_stream(input, std::back_inserter(archive), { .block_size_ = 18 });
  return encoded.frames_ == 2 && decode_fixture<dacoexec::fse::decoder>(archive, std::as_bytes(std::span(input)));
}
