#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <dacoexec/huffman.hpp>
#include <dacoexec/huffman_decoder.hpp>
#include <span>

namespace {
namespace huffman = dacoexec::huffman;
constexpr std::size_t input_limit = 65536;
constexpr std::size_t output_limit = input_limit;
constexpr std::size_t stream_block_size = 1024;

auto round_trip(std::span<std::uint8_t const> input) -> void
{
  auto const archive = huffman::compress(input, { .block_size_ = stream_block_size });
  if (archive != huffman::compress(input, { .block_size_ = stream_block_size })) { std::abort(); }
  std::array<std::byte, stream_block_size> scratch{};
  std::array<std::byte, output_limit> output{};
  huffman::decoder decoder;
  if (!decoder.reset({ stream_block_size, input.size() }, scratch).has_value()) { std::abort(); }
  auto const status = decoder.step(archive, true, output, 4 * input_limit);
  if (!status.has_value() || !decoder.progress().complete_ || decoder.progress().input_bytes_ != archive.size()
      || !std::ranges::equal(std::as_bytes(input), std::span(output).first(decoder.progress().written_))) {
    std::abort();
  }
}
}// namespace

extern "C" auto LLVMFuzzerTestOneInput(std::uint8_t const *data, std::size_t size) -> int
{
  auto const input = std::span(data, size).first(std::min(size, input_limit));
  round_trip(input);
  return 0;
}
