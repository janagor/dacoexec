//! Native DPC1 encoding and verified incremental decoding.
#ifndef DACOEXEC_PPM3_HPP
#define DACOEXEC_PPM3_HPP
#include <cstddef>
#include <cstdint>
#include <dacoexec/detail/arithmetic/range/candidate.hpp>
#include <dacoexec/detail/codec/native_candidate.hpp>
#include <dacoexec/detail/ppm3/input_frame.hpp>
#include <dacoexec/detail/ppm3/pack.hpp>
#include <dacoexec/encoder.hpp>// IWYU pragma: export
#include <dacoexec/ppm3_decoder.hpp>// IWYU pragma: export
#include <dacoexec/result.hpp>
#include <limits>
#include <stop_token>

namespace dacoexec::ppm3 {
enum class entropy_coder : std::uint8_t { ppm_c = 1, ppm_d = 2 };

struct encode_options
{
  std::size_t block_size_ = detail::codec::native_default_block;
  entropy_coder coder_ = entropy_coder::ppm_c;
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
  return detail::arithmetic::encode_profile<detail::ppm3::output_model, detail::ppm3::signature>(
    source, sink, options, stop);
}
}// namespace dacoexec::ppm3
#endif
