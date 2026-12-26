//! Verified D781 decoding. Supply one plaintext frame of caller-owned scratch.
#ifndef DACOEXEC_LZ78_DECODER_HPP
#define DACOEXEC_LZ78_DECODER_HPP
#include <dacoexec/detail/codec/native_decoder.hpp>
#include <dacoexec/detail/lz78/input_frame.hpp>

namespace dacoexec::lz78 {
inline constexpr unsigned decoder_revision = 1;
using limits = detail::codec::native_limits;
using decoder = detail::lz78::input_decoder;
}// namespace dacoexec::lz78
#endif
