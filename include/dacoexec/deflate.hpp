//! \file
//! Raw RFC 1951 streams without zlib or gzip wrappers.
#ifndef DACOEXEC_DEFLATE_HPP
#define DACOEXEC_DEFLATE_HPP

#include <concepts>
#include <cstddef>
#include <cstdint>
#include <dacoexec/detail/concepts.hpp>
#include <dacoexec/detail/deflate/encode.hpp>
#include <dacoexec/detail/deflate/inflate.hpp>
#include <dacoexec/detail/facade_sink.hpp>
#include <dacoexec/detail/io/output_sink.hpp>
#include <iterator>
#include <limits>
#include <ostream>
#include <ranges>
#include <type_traits>
#include <utility>
#include <vector>

namespace dacoexec::deflate {
//! Plaintext bytes per block, from 1 through 65535.
struct stream_options
{
  std::size_t block_size_ = detail::deflate::max_block_size;
};

//! Total output permitted across all blocks. Zero allows empty output only.
struct decode_options
{
  std::uint64_t max_output_bytes_ = std::numeric_limits<std::uint64_t>::max();
};

//! Statistics for a complete stream, including its final partially used byte.
struct stream_statistics
{
  std::uint64_t input_bytes_ = 0;
  std::uint64_t output_bytes_ = 0;
  std::uint64_t blocks_ = 0;
};

//! Write one raw stream of stored, fixed and dynamic blocks to an output iterator,
//! ostream or byte sink. A failure may leave partial output.
template<std::ranges::viewable_range R, class Destination>
  requires detail::byte_input_range<std::views::all_t<R>>
           && (std::derived_from<std::remove_reference_t<Destination>, std::ostream>
               || std::output_iterator<std::remove_cvref_t<Destination>, std::byte>
               || detail::io::byte_output_sink<std::remove_reference_t<Destination>>)
[[nodiscard]] auto compress_stream(R &&source, Destination &&destination, stream_options options = {})
  -> stream_statistics
{
  auto input = std::views::all(std::forward<R>(source));
  auto const stats = detail::with_byte_sink(std::forward<Destination>(destination), [&](auto &sink) -> auto {
    return detail::deflate::encode(input, sink, options.block_size_, detail::deflate::block_encoder{});
  });
  return { stats.input_bytes_, stats.output_bytes_, stats.blocks_ };
}

//! Encode a complete raw stream. Empty input produces one final fixed block.
template<std::ranges::viewable_range R>
  requires detail::byte_input_range<std::views::all_t<R>>
[[nodiscard]] auto compress(R &&source, stream_options options = {}) -> std::vector<std::byte>
{
  std::vector<std::byte> result;
  static_cast<void>(compress_stream(std::forward<R>(source), std::back_inserter(result), options));
  return result;
}

//! Decode a single raw stream to an output iterator, ostream or byte sink.
//! Unused bits in the last byte are ignored. Extra bytes are rejected.
//! Raw streams carry no checksum. A failure may leave partial output.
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
    [&](auto &sink) -> auto { return detail::deflate::inflate(input, sink, options.max_output_bytes_); });
  return { stats.input_bytes_, stats.output_bytes_, stats.blocks_ };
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
}// namespace dacoexec::deflate
#endif// DACOEXEC_DEFLATE_HPP
