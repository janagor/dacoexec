//! Verified DCR1 decoding. Supply decoder::workspace_size(max_frame_size_) caller bytes.
#ifndef DACOEXEC_CONTEXT_RANGE_DECODER_HPP
#define DACOEXEC_CONTEXT_RANGE_DECODER_HPP
#include <dacoexec/detail/codec/native_decoder.hpp>
#include <dacoexec/detail/context_range/input_frame.hpp>

namespace dacoexec::context_range {
inline constexpr unsigned decoder_revision = 1;
using limits = detail::codec::native_limits;
using decoder = detail::context_range::input_decoder;
}// namespace dacoexec::context_range
#endif
