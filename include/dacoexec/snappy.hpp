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
#include <dacoexec/snappy_decoder.hpp>// IWYU pragma: export
#include <iterator>
#include <limits>
#include <ostream>
#include <ranges>
#include <span>
#include <type_traits>
#include <utility>
#include <vector>

namespace dacoexec::snappy {
//! Emit one independent block, including a zero prefix for empty input.
[[nodiscard]] inline auto compress_block(std::span<std::byte const> input,
  std::size_t max_input_bytes = default_block_size) -> std::vector<std::byte>
{
  if (input.size() > max_input_bytes) {
    throw exception(errc::capacity_exceeded, "Snappy plaintext exceeds input limit");
  }
  return detail::snappy::encode(input);
}

//! Maximum plaintext bytes per data chunk, from 1 through 65536.
struct stream_options
{
  std::size_t block_size_ = detail::snappy::chunk_limit;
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

}// namespace dacoexec::snappy
#endif// DACOEXEC_SNAPPY_HPP
