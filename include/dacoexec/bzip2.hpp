//! Native BZh encoding and strict decoding.
#ifndef DACOEXEC_BZIP2_HPP
#define DACOEXEC_BZIP2_HPP
#include <cstddef>
#include <cstdint>
#include <dacoexec/bzip2_decoder.hpp>// IWYU pragma: export
#include <dacoexec/detail/bzip2/common.hpp>
#include <dacoexec/detail/bzip2/output_stream.hpp>
#include <dacoexec/encoder.hpp>// IWYU pragma: export
#include <dacoexec/result.hpp>
#include <limits>
#include <stop_token>

namespace dacoexec::bzip2 {
struct encode_options
{
  //! Block limit in units of 100000 bytes after first RLE, from 1 through 9.
  std::size_t level_ = detail::bzip2::max_level;
  std::uint64_t max_input_bytes_ = std::numeric_limits<std::uint64_t>::max();
  std::uint64_t max_output_bytes_ = std::numeric_limits<std::uint64_t>::max();
};

//! Encode one complete non-randomized BZh member, even for empty input.
template<encode_source Source, encode_sink Sink>
// NOLINTNEXTLINE(cppcoreguidelines-missing-std-forward) Borrow even temporary callbacks as lvalues.
[[nodiscard]] auto encode(Source &&source, Sink &&sink, encode_options options = {}, std::stop_token const &stop = {})
  -> result<encode_statistics>
{ return detail::bzip2::write_member(source, sink, options, stop); }
}// namespace dacoexec::bzip2
#endif
