//! \file
//! Independent raw LZ4 blocks. The caller supplies the complete compressed extent.
#ifndef DACOEXEC_LZ4_HPP
#define DACOEXEC_LZ4_HPP
#include <cstddef>
#include <dacoexec/detail/lz4/decode.hpp>
#include <dacoexec/detail/lz4/encode.hpp>
#include <dacoexec/error.hpp>
#include <span>
#include <vector>

namespace dacoexec::lz4 {
inline constexpr std::size_t default_block_size = 16U << 20U;

struct block_decode_options
{
  std::size_t max_input_bytes_ = 2 * default_block_size;
  std::size_t max_output_bytes_ = default_block_size;
};

//! Emit one independent block, including a zero token for empty input.
[[nodiscard]] inline auto compress_block(std::span<std::byte const> input,
  std::size_t max_input_bytes = default_block_size) -> std::vector<std::byte>
{
  if (input.size() > max_input_bytes) { throw exception(errc::capacity_exceeded, "LZ4 plaintext exceeds input limit"); }
  return detail::lz4::encode(input);
}

//! Decode the entire span. The result size gives the actual number of output bytes.
[[nodiscard]] inline auto decompress_block(std::span<std::byte const> input, block_decode_options options = {})
  -> std::vector<std::byte>
{
  if (input.size() > options.max_input_bytes_) {
    throw exception(errc::capacity_exceeded, "LZ4 block exceeds input limit");
  }
  return detail::lz4::decode(input, options.max_output_bytes_);
}
}// namespace dacoexec::lz4
#endif
