//! Native D781 encoding and verified incremental decoding.
#ifndef DACOEXEC_LZ78_HPP
#define DACOEXEC_LZ78_HPP
#include <cstddef>
#include <cstdint>
#include <dacoexec/detail/codec/native_candidate.hpp>
#include <dacoexec/detail/codec/output_frame.hpp>
#include <dacoexec/detail/lz78/input_frame.hpp>
#include <dacoexec/detail/lz78/pack.hpp>
#include <dacoexec/encoder.hpp>// IWYU pragma: export
#include <dacoexec/lz78_decoder.hpp>// IWYU pragma: export
#include <dacoexec/result.hpp>
#include <limits>
#include <stop_token>

namespace dacoexec::lz78 {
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
{ return detail::codec::encode_archive<detail::lz78::candidate, detail::lz78::signature>(source, sink, options, stop); }
}// namespace dacoexec::lz78
#endif
