#include "../decode.hpp"
#include <cstddef>
#include <dacoexec/adaptive_huffman.hpp>
#include <dacoexec/adaptive_huffman_decoder.hpp>
#include <iterator>
#include <span>
#include <string>
#include <vector>

[[nodiscard]] auto installed_adaptive_huffman_round_trip() -> bool
{
  std::string const input = "ababababZ";
  std::vector<std::byte> archive;
  auto const encoded =
    dacoexec::adaptive_huffman::compress_stream(input, std::back_inserter(archive), { .block_size_ = 8 });
  return encoded.frames_ == 2
         && decode_fixture<dacoexec::adaptive_huffman::decoder>(archive, std::as_bytes(std::span(input)));
}
