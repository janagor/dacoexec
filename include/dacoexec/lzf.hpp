//! Native encoding and strict decoding of raw LZF blocks.
#ifndef DACOEXEC_LZF_HPP
#define DACOEXEC_LZF_HPP
#include <cstdint>
#include <dacoexec/detail/lz/encode_block.hpp>
#include <dacoexec/detail/lzf/block.hpp>
#include <dacoexec/encoder.hpp>// IWYU pragma: export
#include <dacoexec/lzf_decoder.hpp>// IWYU pragma: export
#include <dacoexec/result.hpp>
#include <limits>
#include <stop_token>

namespace dacoexec::lzf {
struct encode_options
{
  std::uint64_t max_input_bytes_ = default_block_size;
  std::uint64_t max_output_bytes_ = std::numeric_limits<std::uint64_t>::max();
};

//! Encode one raw block. Empty input produces no wire bytes.
template<encode_source Source, encode_sink Sink>
// NOLINTNEXTLINE(cppcoreguidelines-missing-std-forward) Borrow even temporary callbacks as lvalues.
[[nodiscard]] auto encode(Source &&source, Sink &&sink, encode_options options = {}, std::stop_token const &stop = {})
  -> result<encode_statistics>
{ return detail::lz::encode_block(source, sink, options, stop, detail::lzf::pack); }
}// namespace dacoexec::lzf
#endif
