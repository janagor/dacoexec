//! Verified DAH1 decoding. Supply one plaintext frame of caller-owned scratch.
#ifndef DACOEXEC_ADAPTIVE_HUFFMAN_DECODER_HPP
#define DACOEXEC_ADAPTIVE_HUFFMAN_DECODER_HPP
#include <dacoexec/detail/adaptive_huffman/input_frame.hpp>
#include <dacoexec/detail/codec/native_decoder.hpp>

namespace dacoexec::adaptive_huffman {
inline constexpr unsigned decoder_revision = 1;
using limits = detail::codec::native_limits;
using decoder = detail::adaptive_huffman::input_decoder;
}// namespace dacoexec::adaptive_huffman
#endif
