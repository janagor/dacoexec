//! Native callback driver for one externally bounded raw block.
#ifndef DACOEXEC_DETAIL_LZ_ENCODE_BLOCK_HPP
#define DACOEXEC_DETAIL_LZ_ENCODE_BLOCK_HPP
#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <dacoexec/detail/codec/encode_io.hpp>
#include <dacoexec/encoder.hpp>
#include <dacoexec/result.hpp>
#include <limits>
#include <span>
#include <stop_token>
#include <vector>

namespace dacoexec::detail::lz {
template<encode_source Source, encode_sink Sink>
auto encode_block(Source &source,
  Sink &sink,
  auto options,
  std::stop_token const &stop,
  auto pack,
  std::uint64_t format_limit = std::numeric_limits<std::uint64_t>::max()) -> codec::encode_result
{
  using result_type = codec::encode_result;
  encode_statistics stats{};
  std::vector<std::byte> input;
  constexpr std::size_t page_size = 4096;
  std::array<std::byte, page_size> page{};
  codec::input_block block{ .limit_ = std::min(options.max_input_bytes_, format_limit) };
  while (!block.final_) {
    block.size_ = 0;
    auto const status = block.fill(source, page, stats.input_bytes_, stop);
    if (auto const *error = status.error_if()) {
      if (error->code_ == errc::input_limit_exceeded && format_limit < options.max_input_bytes_) {
        return result_type::fail({ errc::capacity_exceeded, field::plain_size });
      }
      return result_type::fail(*error);
    }
    if (stop.stop_requested()) { return result_type::success(stats); }
    if (block.size_ > input.max_size() - input.size()) {
      return result_type::fail({ errc::numeric_overflow, field::plain_size });
    }
    auto const part = std::span(page).first(block.size_);
    input.insert(input.end(), part.begin(), part.end());
  }
  std::vector<std::byte> wire;
  auto const packed = pack(input, wire);
  if (auto const *error = packed.error_if()) { return result_type::fail(*error); }
  if (stop.stop_requested()) { return result_type::success(stats); }
  codec::encode_output<Sink> output{ sink, options.max_output_bytes_, stats.output_bytes_ };
  auto const written = output.write(wire);
  if (auto const *error = written.error_if()) { return result_type::fail(*error); }
  stats.blocks_ = 1;
  stats.status_ = encode_status::complete;
  return result_type::success(stats);
}
}// namespace dacoexec::detail::lz
#endif
