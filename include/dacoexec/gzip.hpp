//! Native encoding and incremental decoding.
#ifndef DACOEXEC_GZIP_HPP
#define DACOEXEC_GZIP_HPP

#include <cstddef>
#include <cstdint>
#include <dacoexec/detail/deflate/encode.hpp>
#include <dacoexec/detail/gzip/format.hpp>
#include <dacoexec/detail/gzip/stream.hpp>
#include <dacoexec/encoder.hpp>// IWYU pragma: export
#include <dacoexec/gzip_decoder.hpp>// IWYU pragma: export
#include <dacoexec/result.hpp>
#include <dacoexec/trace.hpp>
#include <limits>
#include <stop_token>

namespace dacoexec::gzip {
struct encode_options
{
  std::size_t block_size_ = detail::deflate::max_block_size;
  std::uint64_t max_input_bytes_ = std::numeric_limits<std::uint64_t>::max();
  std::uint64_t max_output_bytes_ = std::numeric_limits<std::uint64_t>::max();
};

//! Borrow both callbacks for this operation. Only encode_status::complete
//! certifies the output. See docs/encoding.md for limits and cancellation.
template<encode_source Source, encode_sink Sink>
// NOLINTNEXTLINE(cppcoreguidelines-missing-std-forward) Borrow even temporary callbacks as lvalues.
[[nodiscard]] auto encode(Source &&source, Sink &&sink, encode_options options = {}, std::stop_token const &stop = {})
  -> result<encode_statistics>
{ return detail::gzip::encode(source, sink, options, stop); }

//! Observe each decision before writing the selected block. Only the result certifies completion.
template<encode_source Source, encode_sink Sink>
// NOLINTBEGIN(cppcoreguidelines-missing-std-forward) Borrow all callbacks for the duration of this call.
[[nodiscard]] auto encode(Source &&source,
  Sink &&sink,
  encode_options options,
  trace::choice_observer auto &observer,
  std::stop_token const &stop = {}) -> result<encode_statistics>
{
  return detail::deflate::encode_framed(source,
    sink,
    options,
    stop,
    detail::gzip::framing{},
    detail::deflate::choices(observer, detail::gzip::header.size()));
}

// NOLINTEND(cppcoreguidelines-missing-std-forward)
}// namespace dacoexec::gzip
#endif
