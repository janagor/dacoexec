//! \file
//! Streams of non-randomized bzip2 members.
#ifndef DACOEXEC_BZIP2_HPP
#define DACOEXEC_BZIP2_HPP

#include <concepts>
#include <cstddef>
#include <cstdint>
#include <dacoexec/bzip2_decoder.hpp>// IWYU pragma: export
#include <dacoexec/detail/bzip2/encode.hpp>
#include <dacoexec/detail/concepts.hpp>
#include <dacoexec/detail/facade_sink.hpp>
#include <dacoexec/detail/io/output_sink.hpp>
#include <iterator>
#include <ostream>
#include <ranges>
#include <type_traits>
#include <utility>
#include <vector>

namespace dacoexec::bzip2 {
//! Block size in 100000-byte units after first RLE, from 1 through 9.
struct stream_options
{
  std::size_t level_ = detail::bzip2::max_level;
};

//! Byte counts include the header and trailer on the wire side.
//! blocks_ counts data blocks across all members. Empty members contribute zero.
struct stream_statistics
{
  std::uint64_t input_bytes_ = 0;
  std::uint64_t output_bytes_ = 0;
  std::uint64_t blocks_ = 0;
};

//! Write one bzip2 member to an output iterator,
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
    [&](auto &sink) -> auto { return detail::bzip2::encode(input, sink, options.level_); });
  return { stats.input_bytes_, stats.output_bytes_, stats.frames_ };
}

//! Encode a complete bzip2 stream. Empty input produces an empty member.
template<std::ranges::viewable_range R>
  requires detail::byte_input_range<std::views::all_t<R>>
[[nodiscard]] auto compress(R &&source, stream_options options = {}) -> std::vector<std::byte>
{
  std::vector<std::byte> result;
  static_cast<void>(compress_stream(std::forward<R>(source), std::back_inserter(result), options));
  return result;
}

}// namespace dacoexec::bzip2
#endif// DACOEXEC_BZIP2_HPP
