//! Incremental gzip decoding with fixed state and caller-owned pages.
#ifndef DACOEXEC_GZIP_DECODER_HPP
#define DACOEXEC_GZIP_DECODER_HPP
#include <dacoexec/detail/deflate/stream_decoder.hpp>
#include <dacoexec/detail/gzip/input_stream.hpp>

namespace dacoexec::gzip {
inline constexpr unsigned decoder_revision = 1;
using limits = detail::deflate::stream_limits;
using decoder = detail::deflate::stream_decoder<detail::gzip::input_stream>;
}// namespace dacoexec::gzip
#endif
