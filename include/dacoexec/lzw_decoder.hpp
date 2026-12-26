//! Verified DLW1 decoding. Supply one plaintext frame of caller-owned scratch.
#ifndef DACOEXEC_LZW_DECODER_HPP
#define DACOEXEC_LZW_DECODER_HPP
#include <dacoexec/detail/codec/native_decoder.hpp>
#include <dacoexec/detail/lzw/input_frame.hpp>

namespace dacoexec::lzw {
inline constexpr unsigned decoder_revision = 1;
using limits = detail::codec::native_limits;
using decoder = detail::lzw::input_decoder;
}// namespace dacoexec::lzw
#endif
