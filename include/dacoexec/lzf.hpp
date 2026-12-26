//! \file
//! Bounded raw LZF blocks. The caller supplies both block boundaries and the decoded size.
#ifndef DACOEXEC_LZF_HPP
#define DACOEXEC_LZF_HPP
#include <cstddef>
#include <dacoexec/detail/lzf/block.hpp>
#include <dacoexec/error.hpp>
#include <dacoexec/lzf_decoder.hpp>// IWYU pragma: export
#include <span>
#include <vector>

namespace dacoexec::lzf {
//! Empty input encodes as an empty block.
[[nodiscard]] inline auto compress(std::span<std::byte const> input, std::size_t max_input_bytes = default_block_size)
  -> std::vector<std::byte>
{
  if (input.size() > max_input_bytes) { throw exception(errc::capacity_exceeded, "LZF plaintext exceeds input limit"); }
  std::vector<std::byte> output;
  auto const status = detail::lzf::pack(input, output);
  if (auto const *error = status.error_if()) { throw exception(error->code_); }
  return output;
}

}// namespace dacoexec::lzf
#endif
