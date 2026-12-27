//! Strict raw LZF decoding with an externally supplied plaintext size.
#ifndef DACOEXEC_LZF_DECODER_HPP
#define DACOEXEC_LZF_DECODER_HPP
#include <cstddef>
#include <dacoexec/detail/lz/block_size.hpp>
#include <dacoexec/detail/lz/raw_block.hpp>
#include <dacoexec/detail/lzf/input_block.hpp>

namespace dacoexec::lzf {
inline constexpr unsigned decoder_revision = 1;
using limits = detail::lzf::limits;
using decoder = detail::lzf::input_decoder;
}// namespace dacoexec::lzf
#endif
