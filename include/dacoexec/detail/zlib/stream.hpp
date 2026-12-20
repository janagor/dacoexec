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
#include <dacoexec/detail/deflate/inflate.hpp>
#include <dacoexec/detail/io/output_sink.hpp>
#include <dacoexec/error.hpp>
#include <functional>
#include <ranges>
#include <span>
#include <utility>

namespace dacoexec::detail::zlib {
class adler32
{
public:
  void update(std::span<std::byte const> bytes) noexcept
  {
    constexpr std::uint32_t modulus = 65521;
    for (auto value : bytes) {
      low_ = (low_ + std::to_integer<unsigned>(value)) % modulus;
      high_ = (high_ + low_) % modulus;
    }
  }

  [[nodiscard]] auto value() const noexcept -> std::uint32_t
  {
    constexpr unsigned half = 16;
    return (high_ << half) | low_;
  }

private:
  std::uint32_t low_ = 1;
  std::uint32_t high_ = 0;
};

inline constexpr std::array header{ std::byte{ 0x78 }, std::byte{ 0x9c } };
inline constexpr std::size_t trailer_size = 4;
inline constexpr auto overhead = header.size() + trailer_size;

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
      auto &output, std::span<std::byte const> block, bool final) mutable -> void {
      checksum.update(block);
      encode_block(output, block, final);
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

template<byte_input_range R> [[nodiscard]] auto read_header(deflate::bit_reader<R> &input) -> unsigned
{
  constexpr unsigned method_mask = 0x0f;
  constexpr unsigned method = 8;
  constexpr unsigned max_info = 7;
  constexpr unsigned divisor = 31;
  constexpr unsigned dictionary = 0x20;
  auto const cmf = input.read(deflate::octet);
  auto const flags = input.read(deflate::octet);
  auto const info = cmf >> 4U;
  if (((cmf << deflate::octet) | flags) % divisor != 0 || info > max_info) {
    throw exception(errc::invalid_archive, "Invalid zlib header");
  }
  if ((cmf & method_mask) != method || (flags & dictionary) != 0) {
    throw exception(errc::unsupported_coder, "Unsupported zlib method or preset dictionary");
  }
  return 1U << (info + deflate::octet);
}

template<io::byte_output_sink S> struct checksum_sink
{
  std::reference_wrapper<S> sink_;
  adler32 checksum_;

  void write(std::span<std::byte const> bytes)
  {
    checksum_.update(bytes);
    sink_.get().write(bytes);
  }
};

template<byte_input_range R, io::byte_output_sink S>
[[nodiscard]] auto decode(R &source, S &sink, std::uint64_t limit) -> deflate::inflate_statistics
{
  deflate::bit_reader input(source);
  auto const window = read_header(input);
  deflate::inflater stream(std::move(input), limit, deflate::history_limit{ window });
  checksum_sink<S> output{ sink, {} };
  auto stats = deflate::drain(stream, output);
  auto &reader = stream.reader();
  std::uint32_t expected = 0;
  for (std::size_t i = 0; i < trailer_size; ++i) {
    expected = (expected << deflate::octet) | reader.read(deflate::octet);
  }
  if (expected != output.checksum_.value()) { throw exception(errc::checksum_mismatch, "Invalid zlib Adler-32"); }
  if (!reader.empty()) { throw exception(errc::invalid_payload, "Trailing bytes after zlib stream"); }
  codec::checked_add(stats.input_bytes_, overhead);
  return stats;
}
}// namespace dacoexec::detail::zlib
#endif// DACOEXEC_DETAIL_ZLIB_STREAM_HPP
