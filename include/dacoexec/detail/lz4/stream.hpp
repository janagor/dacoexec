//! Single-pass LZ4 frames. The writer emits independent blocks.
#ifndef DACOEXEC_DETAIL_LZ4_STREAM_HPP
#define DACOEXEC_DETAIL_LZ4_STREAM_HPP
#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <dacoexec/detail/codec/stream_statistics.hpp>
#include <dacoexec/detail/concepts.hpp>
#include <dacoexec/detail/io/output_sink.hpp>
#include <dacoexec/detail/lz4/descriptor.hpp>
#include <dacoexec/detail/lz4/encode.hpp>
#include <dacoexec/detail/lz4/format.hpp>
#include <dacoexec/detail/lz4/xxh32.hpp>
#include <dacoexec/detail/support/endian.hpp>
#include <dacoexec/error.hpp>
#include <ranges>
#include <vector>

namespace dacoexec::detail::lz4 {


template<byte_input_range R, io::byte_output_sink S>
[[nodiscard]] auto encode_frame(R &source, S &sink, std::size_t maximum) -> codec::stream_statistics
{
  std::array const fields{ version | independent | content_check, block_id(maximum) };
  codec::stream_statistics stats;
  auto const write = [&](block bytes) -> void {
    codec::checked_add(stats.output_bytes_, bytes.size());
    sink.write(bytes);
  };
  write(support::write_u32_le(frame_magic));
  write(fields);
  write(std::array{ header_check(fields) });
  xxh32 hash;
  std::vector<std::byte> plain;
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
    hash.update(plain);
    auto const encoded = encode(plain);
    bool const stored = encoded.size() >= plain.size();
    block const wire = stored ? block(plain) : block(encoded);
    write(support::write_u32_le(static_cast<std::uint32_t>(wire.size()) | (stored ? stored_flag : 0U)));
    write(wire);
  }
  write(support::write_u32_le(0));
  write(support::write_u32_le(hash.digest()));
  return stats;
}

}// namespace dacoexec::detail::lz4
#endif
