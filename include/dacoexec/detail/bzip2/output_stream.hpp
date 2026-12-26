//! Emit one BZh member with checked source, sink and level limits.
#ifndef DACOEXEC_DETAIL_BZIP2_OUTPUT_STREAM_HPP
#define DACOEXEC_DETAIL_BZIP2_OUTPUT_STREAM_HPP
#include <array>
#include <cstddef>
#include <cstdint>
#include <dacoexec/detail/bzip2/common.hpp>
#include <dacoexec/detail/bzip2/format.hpp>
#include <dacoexec/detail/bzip2/output_bits.hpp>
#include <dacoexec/detail/bzip2/output_block.hpp>
#include <dacoexec/detail/bzip2/records.hpp>
#include <dacoexec/detail/codec/encode_io.hpp>
#include <dacoexec/detail/support/byte.hpp>
#include <dacoexec/encoder.hpp>
#include <dacoexec/result.hpp>
#include <span>
#include <stop_token>

namespace dacoexec::detail::bzip2 {
template<encode_source Source, encode_sink Sink>
auto write_member(Source &source, Sink &sink, auto options, std::stop_token const &stop) -> codec::encode_result
{
  using outcome = codec::encode_result;
  auto const level = options.level_;
  if (level == 0 || level > max_level) { return outcome::fail({ errc::invalid_argument, field::level }); }
  encode_statistics stats{};
  if (stop.stop_requested()) { return outcome::success(stats); }
  output_bits output(codec::encode_output{ sink, options.max_output_bytes_, stats.output_bytes_ });
  for (auto value : { 'B', 'Z', 'h' }) { output.write(static_cast<unsigned>(value), support::bits_per_byte); }
  output.write(level_base + level, support::bits_per_byte);
  auto const header = output.flush();
  if (auto const *error = header.error_if()) { return outcome::fail(*error); }
  if (stop.stop_requested()) { return outcome::success(stats); }

  std::uint32_t combined = 0;
  auto const emit = [&](std::span<std::byte const> encoded, std::uint32_t crc) -> result<void> {
    if (stop.stop_requested()) { return result<void>::success(); }
    auto const packed = write_block(output, encoded, crc);
    if (!packed.has_value()) { return packed; }
    // A block can end mid-byte. Flush only the complete bytes.
    auto const written = output.flush();
    if (!written.has_value()) { return written; }
    ++stats.blocks_;
    combined = combine(combined, crc);
    return result<void>::success();
  };

  records splitter(level * level_unit);
  codec::input_block input{ .limit_ = options.max_input_bytes_ };
  constexpr std::size_t page_size = 4096;
  std::array<std::byte, page_size> page{};
  while (!input.final_) {
    input.size_ = 0;
    auto const read = input.fill(source, page, stats.input_bytes_, stop);
    if (auto const *error = read.error_if()) { return outcome::fail(*error); }
    if (stop.stop_requested()) { return outcome::success(stats); }
    auto const processed = splitter.feed(std::span(page).first(input.size_), emit);
    if (auto const *error = processed.error_if()) { return outcome::fail(*error); }
    if (stop.stop_requested()) { return outcome::success(stats); }
  }
  auto const flushed = splitter.finish(emit);
  if (auto const *error = flushed.error_if()) { return outcome::fail(*error); }
  if (stop.stop_requested()) { return outcome::success(stats); }
  output.write(end_marker, marker_bits);
  output.write(combined, crc_bits);
  auto const done = output.finish();
  if (auto const *error = done.error_if()) { return outcome::fail(*error); }
  stats.members_ = 1;
  stats.status_ = encode_status::complete;
  return outcome::success(stats);
}
}// namespace dacoexec::detail::bzip2
#endif
