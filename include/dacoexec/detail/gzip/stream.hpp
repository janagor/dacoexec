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
#include <dacoexec/detail/deflate/inflate.hpp>
#include <dacoexec/detail/io/output_sink.hpp>
#include <dacoexec/detail/support/crc32.hpp>
#include <dacoexec/detail/support/endian.hpp>
#include <dacoexec/error.hpp>
#include <functional>
#include <span>
#include <utility>

namespace dacoexec::detail::gzip {
inline constexpr std::array header{ std::byte{ 0x1f },
  std::byte{ 0x8b },
  std::byte{ 8 },
  std::byte{},
  std::byte{},
  std::byte{},
  std::byte{},
  std::byte{},
  std::byte{},
  std::byte{ 0xff } };
inline constexpr auto trailer_size = 2 * sizeof(std::uint32_t);

// Only the low 32 bits of the full uncompressed count are stored.
[[nodiscard]] constexpr auto isize(std::uint64_t total) noexcept -> std::uint32_t
{ return static_cast<std::uint32_t>(total); }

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
      auto &output, std::span<std::byte const> block, bool final) mutable -> void {
      checksum = support::extend_crc32(checksum, block);
      encode_block(output, block, final);
    });
  codec::checked_add(stats.output_bytes_, header.size() + trailer_size);
  sink.write(std::span<std::byte const>{ support::write_u32_le(checksum) });
  sink.write(std::span<std::byte const>{ support::write_u32_le(isize(stats.input_bytes_)) });
  return { stats.input_bytes_, stats.output_bytes_, 1 };
}

template<byte_input_range R> void read_header(deflate::bit_reader<R> &input, bool first)
{
  constexpr unsigned fhcrc = 2;
  constexpr unsigned extra = 4;
  constexpr unsigned name = 8;
  constexpr unsigned comment = 16;
  constexpr unsigned reserved = 0xe0;
  std::uint32_t checksum = 0;
  auto const next = [&]() -> unsigned {
    auto const value = input.read(deflate::octet);
    auto const byte = static_cast<std::byte>(value);
    checksum = support::extend_crc32(checksum, std::span(&byte, 1));
    return value;
  };
  auto const id1 = next();
  if (id1 != std::to_integer<unsigned>(header.front()) || next() != std::to_integer<unsigned>(header.at(1))) {
    throw exception(first ? errc::invalid_archive : errc::invalid_payload, "Invalid gzip member signature");
  }
  if (next() != std::to_integer<unsigned>(header.at(2))) {
    throw exception(errc::unsupported_coder, "Unsupported gzip compression method");
  }
  auto const flags = next();
  if ((flags & reserved) != 0) { throw exception(errc::invalid_archive, "Reserved gzip flags"); }
  auto const skip = [&](unsigned count) -> void {
    for (unsigned i = 0; i < count; ++i) { static_cast<void>(next()); }
  };
  constexpr unsigned metadata = 6;// MTIME, XFL and OS
  skip(metadata);
  if ((flags & extra) != 0) {
    auto const low = next();
    skip(low | (next() << deflate::octet));
  }
  for (auto field : { name, comment }) {
    if ((flags & field) != 0) {
      while (next() != 0) { /* Discard untrusted metadata through the terminator. */
      }
    }
  }
  if ((flags & fhcrc) != 0 && input.read(2 * deflate::octet) != static_cast<std::uint16_t>(checksum)) {
    throw exception(errc::checksum_mismatch, "Invalid gzip header CRC");
  }
}

template<byte_input_range R> [[nodiscard]] auto read_word(deflate::bit_reader<R> &input) -> std::uint32_t
{
  std::array<std::byte, sizeof(std::uint32_t)> bytes{};
  for (auto &byte : bytes) { byte = static_cast<std::byte>(input.read(deflate::octet)); }
  return support::read_u32_le(bytes);
}

template<io::byte_output_sink S> struct checksum_sink
{
  std::reference_wrapper<S> sink_;
  std::uint32_t checksum_ = 0;

  void write(std::span<std::byte const> bytes)
  {
    checksum_ = support::extend_crc32(checksum_, bytes);
    sink_.get().write(bytes);
  }
};

template<byte_input_range R, io::byte_output_sink S>
[[nodiscard]] auto decode(R &source, S &sink, std::uint64_t limit) -> codec::stream_statistics
{
  deflate::bit_reader input(source);
  codec::stream_statistics totals;
  while (totals.frames_ == 0 || !input.empty()) {
    read_header(input, totals.frames_ == 0);
    deflate::inflater stream(std::move(input), limit - totals.output_bytes_, deflate::history_limit{});
    checksum_sink<S> output{ sink };
    auto const stats = deflate::drain(stream, output);
    input = std::move(stream.reader());
    auto const checksum = read_word(input);
    auto const size = read_word(input);
    if (checksum != output.checksum_) { throw exception(errc::checksum_mismatch, "Invalid gzip data CRC"); }
    if (size != isize(stats.output_bytes_)) { throw exception(errc::invalid_payload, "Invalid gzip member size"); }
    codec::checked_add(totals.output_bytes_, stats.output_bytes_);
    codec::checked_add(totals.frames_, 1);
  }
  totals.input_bytes_ = input.position() / deflate::octet;
  return totals;
}
}// namespace dacoexec::detail::gzip
#endif// DACOEXEC_DETAIL_GZIP_STREAM_HPP
