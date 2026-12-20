//! \file
//! RFC 1950 streams without preset dictionaries.
#ifndef DACOEXEC_ZLIB_HPP
#define DACOEXEC_ZLIB_HPP

#include <concepts>
#include <cstddef>
#include <cstdint>
#include <dacoexec/detail/concepts.hpp>
#include <dacoexec/detail/deflate/encode.hpp>
#include <dacoexec/detail/facade_sink.hpp>
#include <dacoexec/detail/io/output_sink.hpp>
#include <dacoexec/detail/zlib/stream.hpp>
#include <iterator>
#include <limits>
#include <ostream>
#include <ranges>
#include <type_traits>
#include <utility>
#include <vector>

namespace dacoexec::zlib {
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

//! Byte counts include the header and trailer on the wire side.
//! blocks_ counts DEFLATE blocks, including empty ones.
struct stream_statistics
{
  std::uint64_t input_bytes_ = 0;
  std::uint64_t output_bytes_ = 0;
  std::uint64_t blocks_ = 0;
};

//! Write one zlib stream of stored, fixed and dynamic blocks to an output iterator,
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
  auto const stats = detail::with_byte_sink(std::forward<Destination>(destination),
    [&](auto &sink) -> auto { return detail::zlib::encode(input, sink, options.block_size_); });
  return { stats.input_bytes_, stats.output_bytes_, stats.blocks_ };
}

//! Encode a complete zlib stream. Empty input produces one final fixed block.
template<std::ranges::viewable_range R>
  requires detail::byte_input_range<std::views::all_t<R>>
[[nodiscard]] auto compress(R &&source, stream_options options = {}) -> std::vector<std::byte>
{
  std::vector<std::byte> result;
  static_cast<void>(compress_stream(std::forward<R>(source), std::back_inserter(result), options));
  return result;
}

//! Decode a single zlib stream to an output iterator, ostream or byte sink.
//! The sink may receive all plaintext before Adler-32 and EOF are checked.
//! Extra bytes or a second stream are rejected.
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
    [&](auto &sink) -> auto { return detail::zlib::decode(input, sink, options.max_output_bytes_); });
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
}// namespace dacoexec::zlib
#endif// DACOEXEC_ZLIB_HPP
