//! Incremental archive compression.
#ifndef DACOEXEC_HUFFMAN_STREAM_HPP
#define DACOEXEC_HUFFMAN_STREAM_HPP
#include <dacoexec/detail/codec/stream.hpp>
#include <dacoexec/detail/huffman/archive_format.hpp>

namespace dacoexec::detail::huffman {
/**
 * Compresses a viewable byte input range into a DHF1 archive in one pass.
 *
 * Partitions input into independently owned blocks of at most options.block_size_
 * bytes, choosing RAW or canonical Huffman for each. Writes the archive header
 * before consuming blocks and END after all data. Empty input writes no data
 * frames. Memory is staged per block rather than buffering the complete archive.
 * Output is incremental and non-transactional: accepted bytes, including earlier
 * frames, remain in the sink if source, encoder, allocation, or writing fails.
 * Those exceptions propagate without retry.
 *
 * @param source Input bytes, including unsized and single-pass ranges.
 * @param sink Destination satisfying io::byte_output_sink.
 * @param options Compression block size.
 * @return Completed statistics including archive framing and length tables.
 * @throws dacoexec::exception (errc::invalid_argument) If block_size_ is zero or exceeds max_frame_size,
 *     before the archive header is written.
 * @throws dacoexec::exception (errc::numeric_overflow) If codec counters or statistics overflow.
 *
 * @code
 * io::iterator_sink sink{std::back_inserter(archive)};
 * auto stats = huffman::compress_stream(bytes, sink);
 * @endcode
 *
 * @see stream_statistics
 */
template<std::ranges::viewable_range R, io::byte_output_sink S>
  requires byte_input_range<std::views::all_t<R>>
[[nodiscard]] auto compress_stream(R &&source, S &sink, stream_options options = {}) -> stream_statistics
{ return codec::compress_stream<stream_format>(std::forward<R>(source), sink, options); }

}// namespace dacoexec::detail::huffman
#endif// DACOEXEC_HUFFMAN_STREAM_HPP
