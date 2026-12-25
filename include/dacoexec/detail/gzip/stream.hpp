//! RFC 1952 framing around independent DEFLATE streams.
#ifndef DACOEXEC_DETAIL_GZIP_STREAM_HPP
#define DACOEXEC_DETAIL_GZIP_STREAM_HPP

#include <cstddef>
#include <cstdint>
#include <dacoexec/detail/codec/encode_io.hpp>
#include <dacoexec/detail/deflate/encode.hpp>
#include <dacoexec/detail/gzip/format.hpp>
#include <dacoexec/detail/support/crc32.hpp>
#include <dacoexec/detail/support/endian.hpp>
#include <dacoexec/encoder.hpp>
#include <dacoexec/result.hpp>
#include <span>
#include <stop_token>

namespace dacoexec::detail::gzip {
struct framing
{
  std::uint32_t checksum_ = 0;

  static auto start(auto &output) -> result<void> { return output.write(header); }

  void update(std::span<std::byte const> block) noexcept { checksum_ = support::extend_crc32(checksum_, block); }

  auto finish(auto &output, encode_statistics &stats) const -> result<void>
  {
    auto const crc = output.write(support::write_u32_le(checksum_));
    if (!crc.has_value()) { return crc; }
    auto const size = output.write(support::write_u32_le(isize(stats.input_bytes_)));
    if (size.has_value()) { stats.members_ = 1; }
    return size;
  }
};

auto encode(encode_source auto &source, encode_sink auto &sink, auto options, std::stop_token const &stop)
  -> codec::encode_result
{ return deflate::encode_framed(source, sink, options, stop, framing{}); }
}// namespace dacoexec::detail::gzip
#endif// DACOEXEC_DETAIL_GZIP_STREAM_HPP
