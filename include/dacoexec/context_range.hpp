//! Native DCR1 encoding and verified incremental decoding.
#ifndef DACOEXEC_CONTEXT_RANGE_HPP
#define DACOEXEC_CONTEXT_RANGE_HPP
#include <cstddef>
#include <cstdint>
#include <dacoexec/context_range_decoder.hpp>// IWYU pragma: export
#include <dacoexec/detail/arithmetic/range/candidate.hpp>
#include <dacoexec/detail/codec/native_candidate.hpp>
#include <dacoexec/detail/context_range/input_frame.hpp>
#include <dacoexec/detail/context_range/pack.hpp>
#include <dacoexec/encoder.hpp>// IWYU pragma: export
#include <dacoexec/result.hpp>
#include <limits>
#include <stop_token>

namespace dacoexec::context_range {
enum class entropy_coder : std::uint8_t { range1 = 1, range2 = 2 };

struct encode_options
{
  std::size_t block_size_ = detail::codec::native_default_block;
  entropy_coder coder_ = entropy_coder::range1;
  std::uint64_t max_input_bytes_ = std::numeric_limits<std::uint64_t>::max();
  std::uint64_t max_output_bytes_ = std::numeric_limits<std::uint64_t>::max();
};

//! Borrow both callbacks until completion. Only encode_status::complete
//! certifies the output. See docs/encoding.md for limits and cancellation.
template<encode_source Source, encode_sink Sink>
// NOLINTNEXTLINE(cppcoreguidelines-missing-std-forward) Borrow even temporary callbacks as lvalues.
[[nodiscard]] auto encode(Source &&source, Sink &&sink, encode_options options = {}, std::stop_token const &stop = {})
  -> result<encode_statistics>
{
  return detail::arithmetic::encode_profile<detail::context_range::output_model, detail::context_range::signature>(
    source, sink, options, stop);
}
}// namespace dacoexec::context_range
#endif
