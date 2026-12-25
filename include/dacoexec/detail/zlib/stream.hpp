//! RFC 1950 framing around a single DEFLATE stream.
#ifndef DACOEXEC_DETAIL_ZLIB_STREAM_HPP
#define DACOEXEC_DETAIL_ZLIB_STREAM_HPP

#include <array>
#include <cstddef>
#include <dacoexec/detail/codec/encode_io.hpp>
#include <dacoexec/detail/deflate/encode.hpp>
#include <dacoexec/detail/deflate/input_bits.hpp>
#include <dacoexec/detail/zlib/format.hpp>
#include <dacoexec/encoder.hpp>
#include <dacoexec/result.hpp>
#include <ranges>
#include <span>
#include <stop_token>

namespace dacoexec::detail::zlib {
struct framing
{
  adler32 checksum_;

  static auto start(auto &output) -> result<void> { return output.write(header); }

  void update(std::span<std::byte const> block) noexcept { checksum_.update(block); }

  auto finish(auto &output, encode_statistics & /*stats*/) const -> result<void>
  {
    std::array<std::byte, trailer_size> trailer{};
    auto value = checksum_.value();
    for (auto &byte : std::views::reverse(trailer)) {
      byte = static_cast<std::byte>(value);
      value >>= deflate::octet;
    }
    return output.write(trailer);
  }
};

auto encode(encode_source auto &source, encode_sink auto &sink, auto options, std::stop_token const &stop)
  -> codec::encode_result
{ return deflate::encode_framed(source, sink, options, stop, framing{}); }
}// namespace dacoexec::detail::zlib
#endif// DACOEXEC_DETAIL_ZLIB_STREAM_HPP
