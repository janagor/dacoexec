//! Verified DAN1 decoding. Supply decoder::workspace_size(max_frame_size_) caller bytes.
#ifndef DACOEXEC_ANS_DECODER_HPP
#define DACOEXEC_ANS_DECODER_HPP
#include <dacoexec/detail/ans/input_frame.hpp>
#include <dacoexec/detail/codec/native_decoder.hpp>

namespace dacoexec::ans {
inline constexpr unsigned decoder_revision = 1;
using limits = detail::codec::native_limits;
using decoder = detail::ans::input_decoder;
}// namespace dacoexec::ans
#endif
