//! Native DHF1 writer. Its candidate is reused between successive blocks.
#ifndef DACOEXEC_DETAIL_HUFFMAN_ENCODE_HPP
#define DACOEXEC_DETAIL_HUFFMAN_ENCODE_HPP
#include <cstddef>
#include <cstdint>
#include <dacoexec/detail/codec/output_frame.hpp>
#include <dacoexec/detail/huffman/input_frame.hpp>
#include <dacoexec/detail/huffman/payload.hpp>
#include <dacoexec/encoder.hpp>
#include <dacoexec/result.hpp>
#include <limits>
#include <stop_token>

namespace dacoexec::detail::huffman {
struct encode_options
{
  std::size_t block_size_ = 1U << 20U;
  std::uint64_t max_input_bytes_ = std::numeric_limits<std::uint64_t>::max();
  std::uint64_t max_output_bytes_ = std::numeric_limits<std::uint64_t>::max();
};

auto encode(encode_source auto &source, encode_sink auto &sink, encode_options options, std::stop_token const &stop)
  -> result<encode_statistics>
{ return codec::encode_archive<packed_candidate, signature>(source, sink, options, stop); }
}// namespace dacoexec::detail::huffman
#endif
