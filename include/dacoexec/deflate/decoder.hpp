//! Incremental deflate decoding with fixed state and caller-owned pages.
#ifndef DACOEXEC_DEFLATE_DECODER_HPP
#define DACOEXEC_DEFLATE_DECODER_HPP
#include <dacoexec/detail/deflate/stream_decoder.hpp>

namespace dacoexec::deflate {
inline constexpr unsigned decoder_revision = 1;
using limits = detail::deflate::stream_limits;
using decoder = detail::deflate::stream_decoder<detail::deflate::raw_stream>;
}// namespace dacoexec::deflate
#endif
