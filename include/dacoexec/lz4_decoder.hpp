//! Strict LZ4 decoding. Supply private plaintext storage and, for streams, a linked history ring.
#ifndef DACOEXEC_LZ4_DECODER_HPP
#define DACOEXEC_LZ4_DECODER_HPP
#include <cstddef>
#include <dacoexec/detail/lz/raw_block.hpp>
#include <dacoexec/detail/lz4/input_block.hpp>
#include <dacoexec/detail/lz4/input_stream.hpp>

namespace dacoexec::lz4 {
inline constexpr unsigned decoder_revision = 1;
inline constexpr unsigned block_decoder_revision = 1;
inline constexpr std::size_t default_block_size = detail::lz::default_block_size;
using block_limits = detail::lz::block_limits;
using block_decoder = detail::lz4::raw_decoder;
using limits = detail::lz4::limits;
using decoder = detail::lz4::stream_decoder;
}// namespace dacoexec::lz4
#endif
