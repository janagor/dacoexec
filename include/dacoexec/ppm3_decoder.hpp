//! Verified DPC1 decoding. Supply decoder::workspace_size(max_frame_size_) caller bytes.
#ifndef DACOEXEC_PPM3_DECODER_HPP
#define DACOEXEC_PPM3_DECODER_HPP
#include <dacoexec/detail/codec/native_decoder.hpp>
#include <dacoexec/detail/ppm3/input_frame.hpp>

namespace dacoexec::ppm3 {
inline constexpr unsigned decoder_revision = 1;
using limits = detail::codec::native_limits;
using decoder = detail::ppm3::input_decoder;
}// namespace dacoexec::ppm3
#endif
