//! \file
//! Owned block compression with RAW fallback.
#ifndef DACOEXEC_HUFFMAN_BLOCK_HPP
#define DACOEXEC_HUFFMAN_BLOCK_HPP

#include <dacoexec/detail/huffman/encoder.hpp>
#include <utility>

namespace dacoexec::detail::huffman {

/**
 * Consumes one block. Choose Huffman only when packed bytes plus the complete
 * length table are strictly smaller than the original. RAW moves the buffer.
 * Empty input, ties, widths above max_canonical_bits, and unrepresentable
 * encoded bit totals select RAW. The cost includes the 256-byte length table,
 * but no external framing. Huffman payloads have zero-filled low padding bits.
 *
 * @param block Owned bytes to consume; sequence_ is preserved.
 * @return Independent owned encoded data.
 * @throws dacoexec::exception (errc::numeric_overflow) If frequency counting or tree sums overflow.
 * Allocation failures propagate.
 * @code
 * auto encoded = huffman::compress_block(std::move(block));
 * @endcode
 *
 */
[[nodiscard]] inline auto compress_block(dacoexec::detail::byte_block block) -> encoded_block
{ return encoder{}.encode(std::move(block)); }

}// namespace dacoexec::detail::huffman
#endif// DACOEXEC_HUFFMAN_BLOCK_HPP
