#include "../decode.hpp"
#include "../encode.hpp"
#include <cstddef>
#include <dacoexec/adaptive_huffman/decoder.hpp>
#include <dacoexec/adaptive_huffman/encoder.hpp>
#include <span>
#include <string>
#include <vector>

[[nodiscard]] auto installed_adaptive_huffman_round_trip() -> bool
{
  std::string const input = "ababababZ";
  std::vector<std::byte> archive;
  auto const encoded = encode_fixture(
    std::as_bytes(std::span(input)), archive, dacoexec::adaptive_huffman::encode_options{ .block_size_ = 8 });
  return encoded.value_if() != nullptr && encoded.value_if()->frames_ == 2
         && decode_fixture<dacoexec::adaptive_huffman::decoder>(archive, std::as_bytes(std::span(input)));
}
