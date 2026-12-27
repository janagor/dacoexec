//! Verified DPP1 decoding. Supply decoder::workspace_size(max_frame_size_) caller bytes.
#ifndef DACOEXEC_PPM_DECODER_HPP
#define DACOEXEC_PPM_DECODER_HPP
#include <dacoexec/detail/codec/native_decoder.hpp>
#include <dacoexec/detail/ppm/input_frame.hpp>

namespace dacoexec::ppm {
inline constexpr unsigned decoder_revision = 1;
using limits = detail::codec::native_limits;
using decoder = detail::ppm::input_decoder;
}// namespace dacoexec::ppm
#endif
