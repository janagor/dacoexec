//! Common bounded native encoding loop. The host owns the source, sink and stop state.
#ifndef DACOEXEC_CODEC_ENCODE_IO_HPP
#define DACOEXEC_CODEC_ENCODE_IO_HPP

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <dacoexec/detail/codec/count.hpp>
#include <dacoexec/encoder.hpp>
#include <dacoexec/errc.hpp>
#include <dacoexec/result.hpp>
#include <functional>
#include <span>
#include <stop_token>
#include <vector>

namespace dacoexec::detail::codec {
using encode_result = result<encode_statistics>;

template<encode_sink Sink> struct encode_output
{
  std::reference_wrapper<Sink> sink_;
  std::uint64_t limit_;
  std::reference_wrapper<std::uint64_t> written_;

  encode_output(Sink &sink, std::uint64_t limit, std::uint64_t &written) : sink_(sink), limit_(limit), written_(written)
  {}

  [[nodiscard]] auto write(std::span<std::byte const> bytes) -> result<void>
  {
    if (bytes.empty()) { return result<void>::success(); }
    // A callback taking a span by reference can rebind its argument.
    // Validate its report against the original offer in both directions.
    auto const offered = bytes.size();
    auto next = written_.get();
    auto const counted = advance_count(next, offered, field::output);
    if (!counted.has_value()) { return counted; }
    if (next > limit_) { return result<void>::fail({ errc::output_limit_exceeded, field::output }); }
    auto const written = sink_(bytes);
    if (written.accepted_ > offered) { return result<void>::fail({ errc::invalid_argument, field::output }); }
    written_.get() += written.accepted_;
    if (written.failed_ || written.accepted_ != offered) {
      return result<void>::fail({ errc::io_error, field::output });
    }
    return result<void>::success();
  }
};

struct input_block
{
  std::size_t size_ = 0;
  bool final_ = false;
  std::uint64_t limit_ = 0;

  // Only streams with an explicit last-block flag may have a lookahead byte.
  void retain(std::span<std::byte> page, std::size_t used) noexcept
  {
    size_ -= used;
    if (size_ != 0) { page.front() = page.back(); }
  }

  // At the exact input limit a one-byte probe can still distinguish EOF
  // from excess data. Never forward a failing read or an excess byte.
  // Reads advance a mutable source, including single-pass iterators.
  // cppcheck-suppress constParameterReference
  auto fill(encode_source auto &source, std::span<std::byte> page, std::uint64_t &total, std::stop_token const &stop)
    -> result<void>
  {
    while (size_ < page.size() && !final_ && !stop.stop_requested()) {
      auto space = page.subspan(size_);
      auto const remaining = limit_ - total;
      if (remaining < space.size()) { space = space.first(static_cast<std::size_t>(remaining) + 1); }
      auto const offered = space.size();
      auto const read = source(space);
      if (read.failed_) { return result<void>::fail({ errc::io_error, field::input }); }
      if (read.count_ > offered || (read.count_ == 0 && !read.final_)) {
        return result<void>::fail({ errc::invalid_argument, field::input });
      }
      if (read.count_ > remaining) { return result<void>::fail({ errc::input_limit_exceeded, field::input }); }
      total += read.count_;
      size_ += read.count_;
      final_ = read.final_;
    }
    return result<void>::success();
  }
};

struct block_policy
{
  std::size_t maximum_;
  bool last_block_ = false;
};

// A choice callback can decline the block before its first bit.
inline auto block_cancelled(auto &encoder) -> bool
{
  if constexpr (requires { encoder.cancelled(); }) { return encoder.cancelled(); }
  return false;
}

template<encode_source Source, encode_sink Sink>
auto encode_stream(Source &source,
  Sink &sink,
  auto options,
  std::stop_token const &stop,
  block_policy policy,
  auto make_encoder) -> encode_result
{
  auto const size = options.block_size_;
  if (size == 0 || size > policy.maximum_) { return encode_result::fail({ errc::invalid_argument, field::limits }); }
  encode_statistics stats{};
  if (stop.stop_requested()) { return encode_result::success(stats); }
  encode_output<Sink> const output{ sink, options.max_output_bytes_, stats.output_bytes_ };
  auto encoder = make_encoder(output);
  auto const header = encoder.start();
  if (auto const *error = header.error_if()) { return encode_result::fail(*error); }

  // A DEFLATE or Zstandard block header includes a final flag. Retain one
  // extra byte so even a separate EOF report never forces an extra block.
  std::vector<std::byte> storage(size + static_cast<std::size_t>(policy.last_block_));
  input_block block{ .limit_ = options.max_input_bytes_ };
  auto &completed = policy.last_block_ ? stats.blocks_ : stats.frames_;
  for (;;) {
    auto const read = block.fill(source, storage, stats.input_bytes_, stop);
    if (auto const *error = read.error_if()) { return encode_result::fail(*error); }
    if (stop.stop_requested()) { return encode_result::success(stats); }
    auto const final = block.final_ && block.size_ <= size;
    if (block.size_ != 0 || policy.last_block_) {
      auto const body = encoder.write(std::span<std::byte const>(storage).first(std::min(block.size_, size)), final);
      if (auto const *error = body.error_if()) { return encode_result::fail(*error); }
      if (block_cancelled(encoder)) { return encode_result::success(stats); }
      // A frame consumes at least one byte. Streams with a final flag
      // also need a last block for empty input.
      ++completed;
    }
    if (stop.stop_requested()) { return encode_result::success(stats); }
    if (final) { break; }
    block.retain(storage, size);
  }
  auto const trailer = encoder.finish(stats);
  if (auto const *error = trailer.error_if()) { return encode_result::fail(*error); }
  stats.status_ = encode_status::complete;
  return encode_result::success(stats);
}
}// namespace dacoexec::detail::codec
#endif
