//! Verified DAC1 decoding. Supply decoder::workspace_size(max_frame_size_) caller bytes.
#ifndef DACOEXEC_ARITHMETIC_DECODER_HPP
#define DACOEXEC_ARITHMETIC_DECODER_HPP
#include <dacoexec/detail/arithmetic/input_frame.hpp>
#include <dacoexec/detail/codec/native_decoder.hpp>

namespace dacoexec::arithmetic {
inline constexpr unsigned decoder_revision = 1;
using limits = detail::codec::native_limits;
using decoder = detail::arithmetic::input_decoder;
}// namespace dacoexec::arithmetic
#endif
