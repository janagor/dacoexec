//! Single-pass Snappy framing. Each data chunk has an independent checksum.
#ifndef DACOEXEC_DETAIL_SNAPPY_STREAM_HPP
#define DACOEXEC_DETAIL_SNAPPY_STREAM_HPP
#include <array>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <dacoexec/detail/codec/stream_statistics.hpp>
#include <dacoexec/detail/concepts.hpp>
#include <dacoexec/detail/io/frame_reader.hpp>
#include <dacoexec/detail/io/output_sink.hpp>
#include <dacoexec/detail/snappy/block.hpp>
#include <dacoexec/detail/support/byte.hpp>
#include <dacoexec/detail/support/crc32.hpp>
#include <dacoexec/detail/support/endian.hpp>
#include <dacoexec/error.hpp>
#include <ranges>

namespace dacoexec::detail::snappy {
inline constexpr std::uint32_t chunk_limit = 65536;
inline constexpr unsigned identifier = 0xff;
inline constexpr unsigned skippable = 0x80;
inline constexpr unsigned stored = 1;
inline constexpr unsigned compressed = 0;
inline constexpr std::array magic{ std::byte{ 's' },
  std::byte{ 'N' },
  std::byte{ 'a' },
  std::byte{ 'P' },
  std::byte{ 'p' },
  std::byte{ 'Y' } };

[[nodiscard]] inline auto masked_crc32c(block plain) -> std::uint32_t
{
  constexpr std::uint32_t polynomial = 0x82f63b78U;
  constexpr std::uint32_t delta = 0xa282ead8U;
  constexpr int rotation = 15;
  static constexpr auto table = support::make_crc32_table(polynomial);
  auto value = support::crc32_mask;
  for (auto byte : plain) {
    auto const index = static_cast<std::uint8_t>(value ^ std::to_integer<std::uint8_t>(byte));
    value = (value >> support::bits_per_byte) ^ table.at(index);
  }
  return std::rotr(~value, rotation) + delta;
}

inline auto validate_block_size(std::size_t maximum) -> void
{
  if (maximum == 0 || maximum > chunk_limit) { throw exception(errc::invalid_argument, "Invalid Snappy chunk size"); }
}

template<byte_input_range R, io::byte_output_sink S>
[[nodiscard]] auto encode_stream(R &source, S &sink, std::size_t maximum) -> codec::stream_statistics
{
  validate_block_size(maximum);
  codec::stream_statistics stats;
  auto const write = [&](block bytes) -> void {
    codec::checked_add(stats.output_bytes_, bytes.size());
    sink.write(bytes);
  };
  auto const header = [&](unsigned type, std::size_t length) -> void {
    write(support::write_u32_le(static_cast<std::uint32_t>(type | (length << support::bits_per_byte))));
  };
  header(identifier, magic.size());
  write(magic);
  buffer plain;
  auto cursor = std::ranges::begin(source);
  auto const end = std::ranges::end(source);
  while (cursor != end) {
    plain.clear();
    plain.reserve(maximum);
    while (plain.size() < maximum && cursor != end) {
      plain.push_back(support::to_byte(static_cast<std::ranges::range_value_t<R>>(*cursor)));
      std::ranges::advance(cursor, 1);
    }
    codec::checked_add(stats.input_bytes_, plain.size());
    codec::checked_add(stats.frames_, 1);
    auto const encoded = encode(plain);
    bool const use_raw = encoded.size() < plain.size();
    block const body = use_raw ? block(encoded) : block(plain);
    header(use_raw ? compressed : stored, body.size() + sizeof(std::uint32_t));
    write(support::write_u32_le(masked_crc32c(plain)));
    write(body);
  }
  return stats;
}

template<byte_input_range R>
[[nodiscard]] auto read_data(io::frame_reader<R> &input, unsigned type, std::size_t size, std::uint64_t remaining)
  -> buffer
{
  constexpr auto checksum_size = sizeof(std::uint32_t);
  // Even a single-byte literal has at most five header bytes. No copy costs more.
  constexpr auto largest_block = max_prefix + ((max_prefix + 1) * chunk_limit);
  if (size < checksum_size) { throw exception(errc::invalid_payload, "Missing Snappy checksum"); }
  size -= checksum_size;
  if (size > (type == stored ? chunk_limit : largest_block)) {
    throw exception(errc::invalid_payload, "Oversized Snappy body");
  }
  if (type == stored && size > remaining) {
    throw exception(errc::output_limit_exceeded, "Snappy output exceeds limit");
  }
  auto const expected = input.word();
  buffer body(size);
  input.read(body);
  if (type == compressed) { body = decode<chunk_limit>(body, remaining); }
  if (masked_crc32c(body) != expected) { throw exception(errc::checksum_mismatch, "Incorrect Snappy checksum"); }
  return body;
}

template<byte_input_range R> auto check_identifier(io::frame_reader<R> &input, std::size_t length) -> void
{
  if (length != magic.size()) { throw exception(errc::invalid_archive, "Invalid Snappy identifier size"); }
  for (auto byte : magic) {
    if (input.next() != byte) { throw exception(errc::invalid_archive, "Invalid Snappy identifier"); }
  }
}

template<byte_input_range R, io::byte_output_sink S>
[[nodiscard]] auto decode_stream(R &source, S &sink, std::uint64_t limit) -> codec::stream_statistics
{
  io::frame_reader input(source);
  codec::stream_statistics stats;
  bool seen = false;
  while (!input.empty()) {
    auto const header = input.word();
    auto const type = static_cast<std::uint8_t>(header);
    auto const size = header >> support::bits_per_byte;
    if (type == identifier) {
      check_identifier(input, size);
      seen = true;
    } else if (!seen) {
      throw exception(errc::invalid_archive, "Missing Snappy identifier");
    } else if (type >= skippable) {
      for (auto count = size; count != 0; --count) { static_cast<void>(input.next()); }
    } else if (type == compressed || type == stored) {
      auto const plain = read_data(input, type, size, limit - stats.output_bytes_);
      codec::checked_add(stats.frames_, 1);
      codec::checked_add(stats.output_bytes_, plain.size());
      if (!plain.empty()) {
        // NOLINTNEXTLINE(misc-const-correctness) The sink may take its span by mutable reference.
        block bytes(plain);
        sink.write(bytes);
      }
    } else {
      throw exception(errc::unsupported_coder, "Unknown mandatory Snappy chunk");
    }
  }
  if (!seen) { throw exception(errc::truncated_input, "Missing Snappy stream"); }
  stats.input_bytes_ = input.total();
  return stats;
}
}// namespace dacoexec::detail::snappy
#endif
