//! Optional ordered batch decoding with typed codec failures.
#ifndef DACOEXEC_HUFFMAN_PARALLEL_DECODER_HPP
#define DACOEXEC_HUFFMAN_PARALLEL_DECODER_HPP
#include <cstddef>
#include <cstdint>
#include <dacoexec/detail/codec/checked_parallel.hpp>
#include <dacoexec/detail/codec/frame_header.hpp>
#include <dacoexec/detail/codec/native_fields.hpp>
#include <dacoexec/detail/codec/step.hpp>
#include <dacoexec/detail/huffman/input_frame.hpp>
#include <dacoexec/detail/model/alphabet.hpp>
#include <dacoexec/detail/support/byte.hpp>
#include <dacoexec/result.hpp>
#include <span>

namespace dacoexec::detail::huffman {
struct batch_format
{
  using limits_type = input_limits;
  using frame_type = input_frame;
  static constexpr auto signature = huffman::signature;
  static constexpr auto minima = codec::single_profile;

  static constexpr auto metadata_size(codec::native_kind kind) noexcept -> std::size_t
  { return kind == codec::native_kind::compressed ? model::alphabet_size : 0U; }

  static auto acquire(auto &source, codec::owned_body &frame) -> bool
  {
    auto const metadata = metadata_size(frame.header_.kind_);
    frame.bytes_.resize(metadata + frame.header_.payload_size_);
    return source.read(std::span(frame.bytes_).first(metadata), field::literal_tree)
           && source.read(std::span(frame.bytes_).subspan(metadata), field::body);
  }

  // The source has already acquired the entire table and payload. Validate
  // the table once, then retain it for expansion after allocation.
  static auto preflight(input_frame &frame, codec::step_io &pages) noexcept -> result<void>
  {
    if (!frame.payload_) { return result<void>::fail({ errc::invalid_state, field::body, frame.body_start_ }); }
    auto const ready = frame.payload_->read_table(pages, frame.body_start_);
    if (!ready.has_value()) { return ready; }
    // Every symbol consumes at least one bit.
    auto const bits = static_cast<std::uint64_t>(frame.header_.payload_size_) * support::bits_per_byte;
    if (frame.header_.uncompressed_size_ > bits) {
      constexpr auto distance = (codec::frame_header_size - codec::size_field_offset) * support::bits_per_byte;
      return result<void>::fail({ errc::invalid_payload, field::plain_size, frame.body_start_ - distance });
    }
    return result<void>::success();
  }
};
template<class View, class Sink> using batch_source = codec::checked_decode_source<View, Sink, batch_format>;
using batch_worker = codec::verify_body<batch_format>;
}// namespace dacoexec::detail::huffman
#endif
