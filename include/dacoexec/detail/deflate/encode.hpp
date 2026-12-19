//! Block writers and bounded input staging for raw RFC 1951 streams.
#ifndef DACOEXEC_DEFLATE_ENCODE_HPP
#define DACOEXEC_DEFLATE_ENCODE_HPP

#include <cstddef>
#include <cstdint>
#include <dacoexec/detail/codec/stream_statistics.hpp>
#include <dacoexec/detail/concepts.hpp>
#include <dacoexec/detail/deflate/bits.hpp>
#include <dacoexec/detail/io/output_sink.hpp>
#include <dacoexec/detail/support/byte.hpp>
#include <dacoexec/error.hpp>
#include <limits>
#include <ranges>
#include <span>
#include <vector>

namespace dacoexec::detail::deflate {
inline constexpr std::size_t max_block_size = std::numeric_limits<std::uint16_t>::max();

struct encode_statistics
{
  std::uint64_t input_bytes_ = 0;
  std::uint64_t output_bytes_ = 0;
  std::uint64_t blocks_ = 0;
};

template<class S> void write_stored(bit_writer<S> &output, std::span<std::byte const> block, bool final)
{
  if (block.size() > max_block_size) { throw exception(errc::invalid_argument, "Oversized DEFLATE stored block"); }
  output.write(final, 1);
  output.write(0, 2);
  output.align();
  auto const length = static_cast<unsigned>(block.size());
  output.write(length, max_field_bits);
  output.write(length ^ field_mask(max_field_bits), max_field_bits);
  output.write_aligned(block);
}

template<byte_input_range R, io::byte_output_sink S, class Emit>
[[nodiscard]] auto encode(R &source, S &sink, std::size_t block_size, Emit emit) -> encode_statistics
{
  if (block_size == 0 || block_size > max_block_size) {
    throw exception(errc::invalid_argument, "DEFLATE block size must be in [1, 65535]");
  }
  bit_writer output(sink);
  encode_statistics stats;
  std::vector<std::byte> block;
  block.reserve(block_size);
  // A full block stays pending until the next byte proves BFINAL must be zero.
  // Empty input and exact multiples both end with one final emission.
  for (auto &&value : source) {
    if (block.size() == block_size) {
      emit(output, std::span<std::byte const>(block), false);
      codec::checked_add(stats.blocks_, 1);
      block.clear();
    }
    codec::checked_add(stats.input_bytes_, 1);
    block.push_back(support::to_byte(static_cast<std::ranges::range_value_t<R>>(value)));
  }
  emit(output, std::span<std::byte const>(block), true);
  codec::checked_add(stats.blocks_, 1);
  output.align();
  stats.output_bytes_ = output.position() / octet;
  return stats;
}
}// namespace dacoexec::detail::deflate
#endif// DACOEXEC_DEFLATE_ENCODE_HPP
