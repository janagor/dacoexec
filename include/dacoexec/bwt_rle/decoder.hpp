//! Verified DBR1 decoding. Supply decoder::workspace_size(max_frame_size_) caller bytes.
#ifndef DACOEXEC_BWT_RLE_DECODER_HPP
#define DACOEXEC_BWT_RLE_DECODER_HPP
#include <dacoexec/detail/bwt_rle/input_frame.hpp>
#include <dacoexec/detail/codec/native_decoder.hpp>

namespace dacoexec::bwt_rle {
inline constexpr unsigned decoder_revision = 1;
using limits = detail::codec::native_limits;
using decoder = detail::bwt_rle::input_decoder;
}// namespace dacoexec::bwt_rle
#endif
