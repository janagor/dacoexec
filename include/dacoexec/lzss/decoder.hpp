//! Verified DSS1 decoding. Supply one plaintext frame of caller-owned scratch.
#ifndef DACOEXEC_LZSS_DECODER_HPP
#define DACOEXEC_LZSS_DECODER_HPP
#include <dacoexec/detail/codec/native_decoder.hpp>
#include <dacoexec/detail/lzss/input_frame.hpp>

namespace dacoexec::lzss {
inline constexpr unsigned decoder_revision = 1;
using limits = detail::codec::native_limits;
using decoder = detail::lzss::input_decoder;
}// namespace dacoexec::lzss
#endif
