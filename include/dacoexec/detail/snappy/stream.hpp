//! Single-pass Snappy framing. Each data chunk has an independent checksum.
#ifndef DACOEXEC_DETAIL_SNAPPY_STREAM_HPP
#define DACOEXEC_DETAIL_SNAPPY_STREAM_HPP
#include <array>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <dacoexec/detail/codec/stream_statistics.hpp>
#include <dacoexec/detail/concepts.hpp>
#include <dacoexec/detail/io/output_sink.hpp>
#include <dacoexec/detail/snappy/block.hpp>
#include <dacoexec/detail/snappy/frame_format.hpp>
#include <dacoexec/detail/support/byte.hpp>
#include <dacoexec/detail/support/crc32.hpp>
#include <dacoexec/detail/support/endian.hpp>
#include <dacoexec/error.hpp>
#include <ranges>

namespace dacoexec::detail::snappy {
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

}// namespace dacoexec::detail::snappy
#endif
