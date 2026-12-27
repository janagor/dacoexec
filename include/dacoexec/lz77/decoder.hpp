//! Verified D771 decoding. Supply one plaintext frame of caller-owned scratch.
#ifndef DACOEXEC_LZ77_DECODER_HPP
#define DACOEXEC_LZ77_DECODER_HPP
#include <dacoexec/detail/codec/native_decoder.hpp>
#include <dacoexec/detail/lz77/input_frame.hpp>

namespace dacoexec::lz77 {
inline constexpr unsigned decoder_revision = 1;
using limits = detail::codec::native_limits;
using decoder = detail::lz77::input_decoder;
}// namespace dacoexec::lz77
#endif
