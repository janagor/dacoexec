//! Verified DHF1 decoding. Supply one plaintext frame of caller-owned scratch.
#ifndef DACOEXEC_HUFFMAN_DECODER_HPP
#define DACOEXEC_HUFFMAN_DECODER_HPP
#include <dacoexec/detail/huffman/input_frame.hpp>

namespace dacoexec::huffman {
inline constexpr unsigned decoder_revision = 1;
using limits = detail::huffman::input_limits;
using decoder = detail::huffman::input_decoder;
}// namespace dacoexec::huffman
#endif
