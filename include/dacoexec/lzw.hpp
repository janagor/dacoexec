//! Native DLW1 encoding and verified incremental decoding.
#ifndef DACOEXEC_LZW_HPP
#define DACOEXEC_LZW_HPP
#include <cstddef>
#include <cstdint>
#include <dacoexec/detail/codec/native_candidate.hpp>
#include <dacoexec/detail/codec/output_frame.hpp>
#include <dacoexec/detail/lzw/input_frame.hpp>
#include <dacoexec/detail/lzw/pack.hpp>
#include <dacoexec/encoder.hpp>// IWYU pragma: export
#include <dacoexec/lzw_decoder.hpp>// IWYU pragma: export
#include <dacoexec/result.hpp>
#include <limits>
#include <stop_token>

namespace dacoexec::lzw {
struct encode_options
{
  std::size_t block_size_ = detail::codec::native_default_block;
  std::uint64_t max_input_bytes_ = std::numeric_limits<std::uint64_t>::max();
  std::uint64_t max_output_bytes_ = std::numeric_limits<std::uint64_t>::max();
};

//! Borrow both callbacks until completion. Only encode_status::complete
//! certifies the output. See docs/encoding.md for limits and cancellation.
template<encode_source Source, encode_sink Sink>
// NOLINTNEXTLINE(cppcoreguidelines-missing-std-forward) Borrow even temporary callbacks as lvalues.
[[nodiscard]] auto encode(Source &&source, Sink &&sink, encode_options options = {}, std::stop_token const &stop = {})
  -> result<encode_statistics>
{ return detail::codec::encode_archive<detail::lzw::candidate, detail::lzw::signature>(source, sink, options, stop); }
}// namespace dacoexec::lzw
#endif
