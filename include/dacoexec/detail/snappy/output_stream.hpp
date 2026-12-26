//! Snappy framing with stored ties and a checksum per chunk.
#ifndef DACOEXEC_DETAIL_SNAPPY_OUTPUT_STREAM_HPP
#define DACOEXEC_DETAIL_SNAPPY_OUTPUT_STREAM_HPP
#include <cstddef>
#include <cstdint>
#include <dacoexec/detail/codec/encode_io.hpp>
#include <dacoexec/detail/lz/encode_frame.hpp>
#include <dacoexec/detail/snappy/block.hpp>
#include <dacoexec/detail/snappy/format.hpp>
#include <dacoexec/detail/snappy/frame_format.hpp>
#include <dacoexec/detail/support/byte.hpp>
#include <dacoexec/detail/support/endian.hpp>
#include <dacoexec/encoder.hpp>
#include <dacoexec/result.hpp>
#include <stop_token>

namespace dacoexec::detail::snappy {
template<class Output> struct frame_writer
{
  Output output_;
  buffer encoded_;

  auto header(unsigned type, std::size_t length) -> result<void>
  {
    return output_.write(support::write_u32_le(static_cast<std::uint32_t>(type | (length << support::bits_per_byte))));
  }

  auto start() -> result<void>
  {
    auto const signature = header(identifier, magic.size());
    if (!signature.has_value()) { return signature; }
    return output_.write(magic);
  }

  auto write(block plain, bool /* final */) -> result<void>
  {
    auto const candidate = pack(plain, encoded_);
    if (!candidate.has_value()) { return candidate; }
    bool const smaller = encoded_.size() < plain.size();
    auto const bytes = smaller ? block(encoded_) : plain;
    auto const length = header(smaller ? compressed : stored, bytes.size() + sizeof(std::uint32_t));
    if (!length.has_value()) { return length; }
    chunk_crc crc;
    crc.update(plain);
    auto const checked = output_.write(support::write_u32_le(crc.masked()));
    if (!checked.has_value()) { return checked; }
    return output_.write(bytes);
  }

  static auto finish(encode_statistics const & /* statistics */) -> result<void> { return result<void>::success(); }
};

template<encode_source Source, encode_sink Sink>
auto write_frame(Source &source, Sink &sink, auto options, std::stop_token const &stop) -> codec::encode_result
{
  return lz::encode_frame(
    source, sink, options, stop, chunk_limit, [](auto output) -> auto { return frame_writer{ output, {} }; });
}
}// namespace dacoexec::detail::snappy
#endif
