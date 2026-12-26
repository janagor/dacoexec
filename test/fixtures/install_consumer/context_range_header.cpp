#include "../decode.hpp"
#include <cstddef>
#include <dacoexec/context_range.hpp>
#include <dacoexec/context_range_decoder.hpp>
#include <iterator>
#include <span>
#include <string>
#include <vector>

[[nodiscard]] auto installed_context_range_round_trip() -> bool
{
  std::string const input = "ababababZ";
  std::vector<std::byte> archive;
  auto const encoded =
    dacoexec::context_range::compress_stream(input, std::back_inserter(archive), { .block_size_ = 8 });
  return encoded.frames_ == 2
         && decode_fixture<dacoexec::context_range::decoder>(archive, std::as_bytes(std::span(input)));
}
