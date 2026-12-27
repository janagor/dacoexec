#include "../encode.hpp"
#include <algorithm>
#include <array>
#include <cstddef>
#include <dacoexec/decoder.hpp>
#include <dacoexec/huffman/decoder.hpp>
#include <dacoexec/huffman/encoder.hpp>
#include <span>
#include <vector>

[[nodiscard]] auto installed_huffman_round_trip() -> bool
{
  std::array<char, 5> input{ 'a', 'b', 'c', 'a', 'b' };
  std::vector<std::byte> archive;
  auto const encoded =
    encode_fixture(std::as_bytes(std::span(input)), archive, dacoexec::huffman::encode_options{ .block_size_ = 2 });
  std::array<std::byte, 2> scratch{};
  std::array<std::byte, 5> output{};
  dacoexec::huffman::decoder decoder;
  if (!decoder.reset({ .max_frame_size_ = scratch.size(), .max_output_bytes_ = output.size() }, scratch).has_value()) {
    return false;
  }
  auto const status = decoder.step(archive, true, output, 128);
  return status.has_value() && *status.value_if() == dacoexec::step_status::done && encoded.value_if()
         && encoded.value_if()->frames_ == 3 && decoder.progress().frames_ == 3
         && std::ranges::equal(output, std::as_bytes(std::span(input)));
}
