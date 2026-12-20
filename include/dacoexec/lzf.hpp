//! \file
//! Bounded raw LZF blocks. The caller supplies both block boundaries and the decoded size.
#ifndef DACOEXEC_LZF_HPP
#define DACOEXEC_LZF_HPP
#include <cstddef>
#include <dacoexec/detail/lzf/block.hpp>
#include <dacoexec/error.hpp>
#include <span>
#include <vector>

namespace dacoexec::lzf {
//! Default byte limits. Even a sequence of single-literal packets fits this wire limit.
inline constexpr std::size_t default_block_size = 16U << 20U;

struct decode_options
{
  std::size_t max_input_bytes_ = 2 * default_block_size;
  std::size_t max_output_bytes_ = default_block_size;
};

//! Empty input encodes as an empty block.
[[nodiscard]] inline auto compress(std::span<std::byte const> input, std::size_t max_input_bytes = default_block_size)
  -> std::vector<std::byte>
{
  if (input.size() > max_input_bytes) { throw exception(errc::capacity_exceeded, "LZF plaintext exceeds input limit"); }
  return detail::lzf::encode(input);
}

//! Decode all compressed bytes, returning exactly expected_size bytes or throwing.
[[nodiscard]] inline auto decompress(std::span<std::byte const> input,
  std::size_t expected_size,
  decode_options options = {}) -> std::vector<std::byte>
{
  if (input.size() > options.max_input_bytes_) {
    throw exception(errc::capacity_exceeded, "LZF block exceeds input limit");
  }
  if (expected_size > options.max_output_bytes_) {
    throw exception(errc::output_limit_exceeded, "LZF output exceeds limit");
  }
  if (expected_size > std::vector<std::byte>{}.max_size()) {
    throw exception(errc::numeric_overflow, "LZF result too large");
  }
  return detail::lzf::decode(input, expected_size);
}
}// namespace dacoexec::lzf
#endif
