//! Incremental decoder for a single RFC 1951 stream.
#ifndef DACOEXEC_DEFLATE_INFLATE_HPP
#define DACOEXEC_DEFLATE_INFLATE_HPP

#include <array>
#include <cstddef>
#include <cstdint>
#include <dacoexec/detail/codec/stream_statistics.hpp>
#include <dacoexec/detail/concepts.hpp>
#include <dacoexec/detail/deflate/bits.hpp>
#include <dacoexec/detail/deflate/codes.hpp>
#include <dacoexec/detail/deflate/huffman.hpp>
#include <dacoexec/detail/io/output_sink.hpp>
#include <dacoexec/detail/lz77/history.hpp>
#include <dacoexec/error.hpp>
#include <functional>
#include <span>

namespace dacoexec::detail::deflate {
struct inflate_statistics
{
  std::uint64_t input_bytes_ = 0;
  std::uint64_t output_bytes_ = 0;
  std::uint64_t blocks_ = 0;
};

// One history spans all block types. Reserve the entire operation against
// the cumulative limit before reading stored data or starting an overlap copy.
template<io::byte_output_sink S> class inflate_output
{
public:
  inflate_output(S &sink, std::uint64_t limit) : sink_(sink), remaining_(limit) {}

  template<class R> void stored(bit_reader<R> &input)
  {
    input.align();
    auto const length = input.read(max_field_bits);
    if ((length ^ input.read(max_field_bits)) != field_mask(max_field_bits)) {
      throw exception(errc::invalid_payload, "Invalid DEFLATE stored length");
    }
    reserve(length);
    for (unsigned index = 0; index < length; ++index) { append(static_cast<std::byte>(input.read(octet))); }
  }

  template<class R>
  void compressed(huffman_tree const &literals, bit_reader<R> &input, huffman_tree const &distance_tree)
  {
    for (;;) {
      auto const symbol = literals.decode(input);
      if (symbol == end_of_block) { return; }
      if (symbol < end_of_block) {
        reserve(1);
        append(static_cast<std::byte>(symbol));
      } else {
        auto const length = lengths.decode(symbol, input);
        auto const distance = distances.decode(distance_tree.decode(input), input);
        reserve(length);
        // history::copy updates the sliding window itself.
        history_.copy(distance, length, length, [this](std::byte value) -> void { emit(value); });
      }
    }
  }

  void flush()
  {
    if (pending_ != 0) {
      sink_.get().write(std::span(buffer_).first(pending_));
      pending_ = 0;
    }
  }

  [[nodiscard]] auto remaining() const noexcept -> std::uint64_t { return remaining_; }

private:
  void reserve(unsigned length)
  {
    if (length > remaining_) { throw exception(errc::output_limit_exceeded, "DEFLATE output exceeds limit"); }
    remaining_ -= length;
  }

  void append(std::byte value)
  {
    history_.push(value);
    emit(value);
  }

  void emit(std::byte value)
  {
    buffer_.at(pending_++) = value;
    if (pending_ == buffer_.size()) { flush(); }
  }

  static constexpr std::size_t buffer_size = 4096;
  std::reference_wrapper<S> sink_;
  std::uint64_t remaining_;
  lz77::history history_;
  std::array<std::byte, buffer_size> buffer_{};
  std::size_t pending_ = 0;
};

template<byte_input_range R, io::byte_output_sink S>
[[nodiscard]] auto inflate(R &source, S &sink, std::uint64_t limit) -> inflate_statistics
{
  bit_reader input(source);
  inflate_output output(sink, limit);
  std::uint64_t blocks = 0;
  bool final = false;
  while (!final) {
    final = input.read(1) != 0;
    switch (input.read(2)) {
    case 0:
      output.stored(input);
      break;
    case 1:
      output.compressed(fixed_literals, input, fixed_distances);
      break;
    default:
      throw exception(errc::invalid_payload, "Invalid DEFLATE block type");
    }
    codec::checked_add(blocks, 1);
  }
  input.align();
  if (!input.empty()) { throw exception(errc::invalid_payload, "Trailing bytes after DEFLATE stream"); }
  output.flush();
  return { .input_bytes_ = input.position() / octet, .output_bytes_ = limit - output.remaining(), .blocks_ = blocks };
}
}// namespace dacoexec::detail::deflate
#endif// DACOEXEC_DEFLATE_INFLATE_HPP
