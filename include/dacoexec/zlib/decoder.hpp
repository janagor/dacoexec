//! Incremental zlib decoding with fixed state and caller-owned pages.
#ifndef DACOEXEC_ZLIB_DECODER_HPP
#define DACOEXEC_ZLIB_DECODER_HPP
#include <dacoexec/detail/deflate/stream_decoder.hpp>
#include <dacoexec/detail/zlib/input_stream.hpp>

namespace dacoexec::zlib {
inline constexpr unsigned decoder_revision = 1;
using limits = detail::deflate::stream_limits;
using decoder = detail::deflate::stream_decoder<detail::zlib::input_stream>;
}// namespace dacoexec::zlib
#endif
