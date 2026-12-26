//! Strict incremental decoding of concatenated, non-randomized BZh members.
#ifndef DACOEXEC_BZIP2_DECODER_HPP
#define DACOEXEC_BZIP2_DECODER_HPP
#include <dacoexec/detail/bzip2/input_stream.hpp>

namespace dacoexec::bzip2 {
inline constexpr unsigned decoder_revision = 1;
using limits = detail::bzip2::limits;
using decoder = detail::bzip2::stream_decoder;
}// namespace dacoexec::bzip2
#endif
