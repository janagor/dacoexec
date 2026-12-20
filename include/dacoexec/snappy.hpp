//! \file
//! Snappy raw blocks and framed streams.
#ifndef DACOEXEC_SNAPPY_HPP
#define DACOEXEC_SNAPPY_HPP

#include <concepts>
#include <cstddef>
#include <cstdint>
#include <dacoexec/detail/concepts.hpp>
#include <dacoexec/detail/facade_sink.hpp>
#include <dacoexec/detail/io/output_sink.hpp>
#include <dacoexec/detail/snappy/block.hpp>
#include <dacoexec/detail/snappy/stream.hpp>
#include <dacoexec/error.hpp>
#include <iterator>
#include <limits>
#include <ostream>
#include <ranges>
#include <span>
#include <type_traits>
#include <utility>
#include <vector>

namespace dacoexec::snappy {
inline constexpr std::size_t default_block_size = 16U << 20U;

struct block_decode_options
{
  std::size_t max_input_bytes_ = 2 * default_block_size;
  std::size_t max_output_bytes_ = default_block_size;
};

//! Emit one independent block, including a zero prefix for empty input.
[[nodiscard]] inline auto compress_block(std::span<std::byte const> input,
  std::size_t max_input_bytes = default_block_size) -> std::vector<std::byte>
{
  if (input.size() > max_input_bytes) {
    throw exception(errc::capacity_exceeded, "Snappy plaintext exceeds input limit");
  }
  return detail::snappy::encode(input);
}

//! Decode the entire span. The result size gives the actual number of output bytes.
[[nodiscard]] inline auto decompress_block(std::span<std::byte const> input, block_decode_options options = {})
  -> std::vector<std::byte>
{
  if (input.size() > options.max_input_bytes_) {
    throw exception(errc::capacity_exceeded, "Snappy block exceeds input limit");
  }
  return detail::snappy::decode(input, options.max_output_bytes_);
}

//! Maximum plaintext bytes per data chunk, from 1 through 65536.
struct stream_options
{
  std::size_t block_size_ = detail::snappy::chunk_limit;
};

//! Total output permitted across all data chunks.
struct decode_options
{
  std::uint64_t max_output_bytes_ = std::numeric_limits<std::uint64_t>::max();
};

//! Wire counts include all headers, checksums and skipped chunks.
//! chunks_ counts compressed and uncompressed data chunks, including empty ones.
struct stream_statistics
{
  std::uint64_t input_bytes_ = 0;
  std::uint64_t output_bytes_ = 0;
  std::uint64_t chunks_ = 0;
};

//! Write a stream identifier followed by independently checksummed data chunks. Failures can leave a prefix.
template<std::ranges::viewable_range R, class Destination>
  requires detail::byte_input_range<std::views::all_t<R>>
           && (std::derived_from<std::remove_reference_t<Destination>, std::ostream>
               || std::output_iterator<std::remove_cvref_t<Destination>, std::byte>
               || detail::io::byte_output_sink<std::remove_reference_t<Destination>>)
[[nodiscard]] auto compress_stream(R &&source, Destination &&destination, stream_options options = {})
  -> stream_statistics
{
  auto input = std::views::all(std::forward<R>(source));
  auto const stats = detail::with_byte_sink(std::forward<Destination>(destination),
    [&](auto &sink) -> auto { return detail::snappy::encode_stream(input, sink, options.block_size_); });
  return { stats.input_bytes_, stats.output_bytes_, stats.frames_ };
}

//! Encode one complete Snappy stream. Empty input produces only the identifier.
template<std::ranges::viewable_range R>
  requires detail::byte_input_range<std::views::all_t<R>>
[[nodiscard]] auto compress(R &&source, stream_options options = {}) -> std::vector<std::byte>
{
  std::vector<std::byte> result;
  static_cast<void>(compress_stream(std::forward<R>(source), std::back_inserter(result), options));
  return result;
}

//! Decode concatenated Snappy streams to an output iterator, ostream or byte sink.
//! Each data chunk is checked before publication. Earlier chunks remain visible on a later failure.
//! Skippable chunks are ignored. The initial identifier is required.
template<std::ranges::viewable_range R, class Destination>
  requires detail::byte_input_range<std::views::all_t<R>>
           && (std::derived_from<std::remove_reference_t<Destination>, std::ostream>
               || std::output_iterator<std::remove_cvref_t<Destination>, std::byte>
               || detail::io::byte_output_sink<std::remove_reference_t<Destination>>)
[[nodiscard]] auto decompress_stream(R &&source, Destination &&destination, decode_options options = {})
  -> stream_statistics
{
  auto input = std::views::all(std::forward<R>(source));
  auto const stats = detail::with_byte_sink(std::forward<Destination>(destination),
    [&](auto &sink) -> auto { return detail::snappy::decode_stream(input, sink, options.max_output_bytes_); });
  return { stats.input_bytes_, stats.output_bytes_, stats.frames_ };
}

//! Decode one complete stream. No vector is returned on failure.
template<std::ranges::viewable_range R>
  requires detail::byte_input_range<std::views::all_t<R>>
[[nodiscard]] auto decompress(R &&source, decode_options options = {}) -> std::vector<std::byte>
{
  std::vector<std::byte> result;
  static_cast<void>(decompress_stream(std::forward<R>(source), std::back_inserter(result), options));
  return result;
}
}// namespace dacoexec::snappy
#endif// DACOEXEC_SNAPPY_HPP
