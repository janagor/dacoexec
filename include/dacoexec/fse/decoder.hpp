//! Verified DFE1 decoding. Supply decoder::workspace_size(max_frame_size_) caller bytes.
#ifndef DACOEXEC_FSE_DECODER_HPP
#define DACOEXEC_FSE_DECODER_HPP
#include <dacoexec/detail/codec/native_decoder.hpp>
#include <dacoexec/detail/fse/input_frame.hpp>

namespace dacoexec::fse {
inline constexpr unsigned decoder_revision = 1;
using limits = detail::codec::native_limits;
using decoder = detail::fse::input_decoder;
}// namespace dacoexec::fse
#endif
