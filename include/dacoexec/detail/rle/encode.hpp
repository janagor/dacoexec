//! DRL1 encoding. The only candidate body is reused from frame to frame.
#ifndef DACOEXEC_DETAIL_RLE_ENCODE_HPP
#define DACOEXEC_DETAIL_RLE_ENCODE_HPP

#include <array>
#include <cstddef>
#include <cstdint>
#include <dacoexec/detail/codec/encode_io.hpp>
#include <dacoexec/detail/codec/frame_header.hpp>
#include <dacoexec/detail/codec/native_fields.hpp>
#include <dacoexec/detail/rle/packets.hpp>
#include <dacoexec/detail/support/crc32.hpp>
#include <dacoexec/encoder.hpp>
#include <dacoexec/result.hpp>
#include <span>
#include <stop_token>
#include <vector>

namespace dacoexec::detail::rle {
inline constexpr std::size_t default_block_size = 1U << 20U;
inline constexpr auto signature = codec::native_magic<std::array{ 'D', 'R', 'L', '1' }>;

template<class Output> struct frame_encoder
{
  Output output_;
  std::vector<std::byte> candidate_;

  auto start() -> result<void> { return output_.write(signature); }

  auto write(std::span<std::byte const> plain, bool /*final*/) -> result<void>
  {
    auto const encoded = build_packets(plain, {}, candidate_);
    if (!encoded.has_value()) { return encoded; }
    bool const compressed = candidate_.size() < plain.size();
    auto const body = compressed ? std::span<std::byte const>(candidate_) : plain;
    // The block policy caps both sizes at 16 MiB before narrowing.
    codec::native_header const header{ .kind_ = compressed ? codec::native_kind::compressed : codec::native_kind::raw,
      .uncompressed_size_ = static_cast<std::uint32_t>(plain.size()),
      .payload_size_ = static_cast<std::uint32_t>(body.size()),
      .crc32_ = support::crc32(plain) };
    auto const written = output_.write(codec::encode_frame_header(header));
    if (!written.has_value()) { return written; }
    return output_.write(body);
  }

  auto finish(encode_statistics & /*stats*/) -> result<void>
  { return output_.write(codec::encode_frame_header(codec::native_header{})); }
};

auto encode(encode_source auto &source, encode_sink auto &sink, auto options, std::stop_token const &stop)
  -> codec::encode_result
{
  return codec::encode_stream(
    source, sink, options, stop, { .maximum_ = codec::native_max_frame }, [](auto output) -> auto {
      return frame_encoder{ .output_ = output, .candidate_ = {} };
    });
}
}// namespace dacoexec::detail::rle
#endif
