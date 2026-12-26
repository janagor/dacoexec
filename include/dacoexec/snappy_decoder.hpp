//! Strict SNAPPY decoding. Supply private plaintext storage and, for streams, a checksummed chunk.
#ifndef DACOEXEC_SNAPPY_DECODER_HPP
#define DACOEXEC_SNAPPY_DECODER_HPP
#include <cstddef>
#include <dacoexec/detail/lz/raw_block.hpp>
#include <dacoexec/detail/snappy/input_block.hpp>
#include <dacoexec/detail/snappy/input_stream.hpp>

namespace dacoexec::snappy {
inline constexpr unsigned decoder_revision = 1;
inline constexpr unsigned block_decoder_revision = 1;
inline constexpr std::size_t default_block_size = detail::lz::default_block_size;
using block_limits = detail::lz::block_limits;
using block_decoder = detail::snappy::raw_decoder;
using limits = detail::snappy::limits;
using decoder = detail::snappy::stream_decoder;
}// namespace dacoexec::snappy
#endif
