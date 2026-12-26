//! Write a single non-randomized bzip2 member with two identical code tables.
#ifndef DACOEXEC_DETAIL_BZIP2_ENCODE_HPP
#define DACOEXEC_DETAIL_BZIP2_ENCODE_HPP

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <dacoexec/detail/bwt/transform.hpp>
#include <dacoexec/detail/bzip2/block.hpp>
#include <dacoexec/detail/bzip2/format.hpp>
#include <dacoexec/detail/bzip2/output_block.hpp>
#include <dacoexec/detail/codec/stream_statistics.hpp>
#include <dacoexec/detail/concepts.hpp>
#include <dacoexec/detail/deflate/bits.hpp>
#include <dacoexec/detail/deflate/dynamic.hpp>
#include <dacoexec/detail/io/output_sink.hpp>
#include <dacoexec/detail/support/byte.hpp>
#include <dacoexec/error.hpp>
#include <functional>
#include <span>

namespace dacoexec::detail::bzip2 {
template<io::byte_output_sink S> class writer
{
public:
  explicit writer(S &sink) : sink_(sink) {}

  void write(std::uint64_t value, unsigned width)
  {
    if (width > marker_bits || value >= (std::uint64_t{ 1 } << width)) {
      throw exception(errc::invalid_argument, "Invalid bzip2 field");
    }
    buffer_ = (buffer_ << width) | value;
    pending_ += width;
    while (pending_ >= support::bits_per_byte) {
      pending_ -= support::bits_per_byte;
      auto const byte = static_cast<std::byte>(buffer_ >> pending_);
      codec::checked_add(size_, 1);
      io::write_bytes(sink_.get(), std::span(&byte, 1));
    }
  }

  [[nodiscard]] auto finish() -> std::uint64_t
  {
    if (pending_ != 0) { write(0, support::bits_per_byte - pending_); }
    return size_;
  }

private:
  std::reference_wrapper<S> sink_;
  std::uint64_t size_ = 0;
  std::uint64_t buffer_ = 0;
  unsigned pending_ = 0;
};

template<byte_input_range R, io::byte_output_sink S>
[[nodiscard]] auto encode(R &source, S &sink, std::size_t level) -> codec::stream_statistics
{
  auto const capacity = block_limit(level);
  writer output(sink);
  for (auto value : { 'B', 'Z', 'h' }) { output.write(static_cast<unsigned>(value), support::bits_per_byte); }
  output.write(level_base + level, support::bits_per_byte);
  codec::stream_statistics stats;
  std::uint32_t combined = 0;
  stats.input_bytes_ =
    split_blocks(source, capacity, [&](std::span<std::byte const> encoded, std::uint32_t crc) -> void {
      auto const status = write_block(output, encoded, crc);
      if (auto const *error = status.error_if()) { throw exception(error->code_, "Invalid BZh block"); }
      combined = combine(combined, crc);
      codec::checked_add(stats.frames_, 1);
    });
  output.write(end_marker, marker_bits);
  output.write(combined, crc_bits);
  stats.output_bytes_ = output.finish();
  return stats;
}
}// namespace dacoexec::detail::bzip2
#endif
