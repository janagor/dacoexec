//! RFC 1950 framing around a single DEFLATE stream.
#ifndef DACOEXEC_DETAIL_ZLIB_STREAM_HPP
#define DACOEXEC_DETAIL_ZLIB_STREAM_HPP

#include <array>
#include <cstddef>
#include <cstdint>
#include <dacoexec/detail/codec/stream_statistics.hpp>
#include <dacoexec/detail/concepts.hpp>
#include <dacoexec/detail/deflate/bits.hpp>
#include <dacoexec/detail/deflate/encode.hpp>
#include <dacoexec/detail/io/output_sink.hpp>
#include <dacoexec/detail/zlib/format.hpp>
#include <ranges>
#include <span>

namespace dacoexec::detail::zlib {
template<byte_input_range R, io::byte_output_sink S>
[[nodiscard]] auto encode(R &source, S &sink, std::size_t block_size) -> deflate::encode_statistics
{
  deflate::validate_block_size(block_size);
  sink.write(std::span<std::byte const>{ header });
  adler32 checksum;
  auto stats = deflate::encode(source,
    sink,
    block_size,
    [&checksum, encode_block = deflate::block_encoder{}](
      auto &output, std::span<std::byte const> block, bool final) mutable -> result<void> {
      checksum.update(block);
      return encode_block(output, block, final);
    });
  codec::checked_add(stats.output_bytes_, overhead);
  std::array<std::byte, trailer_size> trailer{};
  auto value = checksum.value();
  for (auto &byte : std::views::reverse(trailer)) {
    byte = static_cast<std::byte>(value);
    value >>= deflate::octet;
  }
  sink.write(std::span<std::byte const>{ trailer });
  return stats;
}

}// namespace dacoexec::detail::zlib
#endif// DACOEXEC_DETAIL_ZLIB_STREAM_HPP
