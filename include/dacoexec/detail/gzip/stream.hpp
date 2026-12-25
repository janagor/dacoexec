//! RFC 1952 framing around independent DEFLATE streams.
#ifndef DACOEXEC_DETAIL_GZIP_STREAM_HPP
#define DACOEXEC_DETAIL_GZIP_STREAM_HPP

#include <array>
#include <cstddef>
#include <cstdint>
#include <dacoexec/detail/codec/stream_statistics.hpp>
#include <dacoexec/detail/concepts.hpp>
#include <dacoexec/detail/deflate/bits.hpp>
#include <dacoexec/detail/deflate/encode.hpp>
#include <dacoexec/detail/gzip/format.hpp>
#include <dacoexec/detail/io/output_sink.hpp>
#include <dacoexec/detail/support/crc32.hpp>
#include <dacoexec/detail/support/endian.hpp>
#include <span>

namespace dacoexec::detail::gzip {
template<byte_input_range R, io::byte_output_sink S>
[[nodiscard]] auto encode(R &source, S &sink, std::size_t block_size) -> codec::stream_statistics
{
  deflate::validate_block_size(block_size);
  sink.write(std::span<std::byte const>{ header });
  std::uint32_t checksum = 0;
  auto stats = deflate::encode(source,
    sink,
    block_size,
    [&checksum, encode_block = deflate::block_encoder{}](
      auto &output, std::span<std::byte const> block, bool final) mutable -> result<void> {
      checksum = support::extend_crc32(checksum, block);
      return encode_block(output, block, final);
    });
  codec::checked_add(stats.output_bytes_, header.size() + trailer_size);
  sink.write(std::span<std::byte const>{ support::write_u32_le(checksum) });
  sink.write(std::span<std::byte const>{ support::write_u32_le(isize(stats.input_bytes_)) });
  return { stats.input_bytes_, stats.output_bytes_, 1 };
}

}// namespace dacoexec::detail::gzip
#endif// DACOEXEC_DETAIL_GZIP_STREAM_HPP
