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
#include <dacoexec/detail/lz4/decode.hpp>
#include <dacoexec/detail/lz4/descriptor.hpp>
#include <dacoexec/detail/lz4/encode.hpp>
#include <dacoexec/detail/lz4/xxh32.hpp>
#include <dacoexec/detail/support/endian.hpp>
#include <dacoexec/error.hpp>
#include <ranges>
#include <vector>

namespace dacoexec::detail::lz4 {
inline constexpr std::uint32_t stored_flag = 0x80000000U;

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

// A sliding suffix with a spare window to amortize compaction for tiny blocks.
class linked_history
{
  std::vector<std::byte> data_;

public:
  [[nodiscard]] auto dictionary() const -> block { return block(data_).last(std::min(data_.size(), window)); }

  void append(block plain)
  {
    if (plain.empty()) { return; }
    constexpr auto capacity = 2 * window;
    data_.reserve(capacity);
    if (plain.size() >= window) {
      data_.clear();
      plain = plain.last(window);
    } else if (data_.size() + plain.size() > capacity) {
      data_.erase(data_.begin(), data_.end() - window);
    }
    data_.insert(data_.end(), plain.begin(), plain.end());
  }
};

template<byte_input_range R>
[[nodiscard]] auto read_data(frame_reader<R> &input,
  descriptor const &header,
  std::uint32_t field,
  block dictionary,
  std::uint64_t remaining) -> std::vector<std::byte>
{
  auto const size = field & ~stored_flag;
  if (size > header.maximum_) { throw exception(errc::invalid_payload, "LZ4 block exceeds declared maximum"); }
  bool const stored = (field & stored_flag) != 0;
  if (stored && size > remaining) { throw exception(errc::output_limit_exceeded, "LZ4 stored block exceeds limit"); }
  std::vector<std::byte> wire(size);
  input.read(wire);
  if (header.has(block_check) && input.word() != checksum(wire)) {
    throw exception(errc::checksum_mismatch, "Invalid LZ4 block checksum");
  }
  if (stored) { return wire; }
  auto const ceiling = std::min<std::uint64_t>(remaining, header.maximum_);
  try {
    return decode(wire, static_cast<std::size_t>(ceiling), dictionary);
  } catch (exception const &error) {
    if (error.code() == errc::output_limit_exceeded && ceiling == header.maximum_) {
      throw exception(errc::invalid_payload, "Decoded LZ4 block exceeds declared maximum");
    }
    throw;
  }
}

template<byte_input_range R, io::byte_output_sink S>
void decode_frame(frame_reader<R> &input, S &sink, std::uint64_t limit, codec::stream_statistics &stats)
{
  auto const header = read_descriptor(input);
  auto const start = stats.output_bytes_;
  if (header.size_ && *header.size_ > limit - start) {
    throw exception(errc::output_limit_exceeded, "LZ4 content size exceeds limit");
  }
  linked_history history;
  xxh32 hash;
  while (auto const field = input.word()) {
    auto const plain = read_data(input, header, field, history.dictionary(), limit - stats.output_bytes_);
    codec::checked_add(stats.frames_, 1);
    codec::checked_add(stats.output_bytes_, plain.size());
    if (header.size_ && stats.output_bytes_ - start > *header.size_) {
      throw exception(errc::invalid_payload, "LZ4 content exceeds declared size");
    }
    if (!header.has(independent)) { history.append(plain); }
    if (header.has(content_check)) { hash.update(plain); }
    if (!plain.empty()) {
      // NOLINTNEXTLINE(misc-const-correctness) The sink may take its span by mutable reference.
      block bytes(plain);
      sink.write(bytes);
    }
  }
  if (header.size_ && stats.output_bytes_ - start != *header.size_) {
    throw exception(errc::invalid_payload, "Incorrect LZ4 content size");
  }
  if (header.has(content_check) && input.word() != hash.digest()) {
    throw exception(errc::checksum_mismatch, "Invalid LZ4 content checksum");
  }
}

template<byte_input_range R, io::byte_output_sink S>
[[nodiscard]] auto decode_frames(R &source, S &sink, std::uint64_t limit) -> codec::stream_statistics
{
  frame_reader input(source);
  codec::stream_statistics stats;
  bool seen = false;
  while (!input.empty()) {
    auto const magic = input.word();
    if ((magic & skip_mask) == skip_magic) {
      for (auto count = input.word(); count != 0; --count) { static_cast<void>(input.next()); }
    } else if (magic == frame_magic) {
      decode_frame(input, sink, limit, stats);
      seen = true;
    } else {
      throw exception(seen ? errc::invalid_payload : errc::invalid_archive, "Invalid LZ4 magic");
    }
  }
  if (!seen) { throw exception(errc::truncated_input, "Missing LZ4 data frame"); }
  stats.input_bytes_ = input.total();
  return stats;
}
}// namespace dacoexec::detail::lz4
#endif
