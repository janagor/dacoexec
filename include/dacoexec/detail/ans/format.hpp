//! \file
//! DAN1: eight-byte magic (DAN1 and four zero bytes), followed by frames.
//! Each frame has a tag and little-endian uint32 output size, payload size,
//! and uncompressed IEEE CRC32. Tags: RAW=0, rANS=1, tANS=2, rANS4=3, END=255. END fields
//! are zero and no bytes follow. Each compressed frame carries one precision byte, a uint16 entry count, and sorted
//! (uint8 symbol, uint16 frequency-minus-one) entries before its payload (excluded from payload size).
//! Payload includes all little-endian decoder states. Sizes are bounded to 16 MiB.

#ifndef DACOEXEC_ANS_FORMAT_HPP
#define DACOEXEC_ANS_FORMAT_HPP

#include <dacoexec/detail/ans/block.hpp>
#include <dacoexec/detail/codec/frame_header.hpp>
#include <dacoexec/detail/io/output_sink.hpp>
#include <dacoexec/detail/support/endian.hpp>
#include <dacoexec/error.hpp>

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <span>

namespace dacoexec::detail::ans {
//! Default source block bound for compression: 1 MiB.
inline constexpr std::size_t default_block_size = 1U << 20U;
inline constexpr std::size_t max_frame_size = 16U << 20U;
inline constexpr std::size_t archive_header_size = 8;
using codec::frame_header_size;
using codec::size_field_offset;
using codec::payload_field_offset;
using codec::crc_field_offset;
inline constexpr std::array<std::byte, archive_header_size> archive_header_bytes{ std::byte{ 'D' },
  std::byte{ 'A' },
  std::byte{ 'N' },
  std::byte{ '1' },
  std::byte{ 0 },
  std::byte{ 0 },
  std::byte{ 0 },
  std::byte{ 0 } };
enum class frame_kind : std::uint8_t { raw = 0x00, rans = 0x01, tans = 0x02, rans4 = 0x03, end = 0xFF };

struct frame_header
{
  //! Wire tag; END is the default empty header.
  frame_kind kind_ = frame_kind::end;
  //! Exact output bytes of this frame; zero for END.
  std::uint32_t uncompressed_size_ = 0;
  //! Payload bytes, excluding the normalized model; zero for END.
  std::uint32_t payload_size_ = 0;
  //! IEEE CRC32 of uncompressed bytes; zero for END.
  std::uint32_t crc32_ = 0;
};

struct encoded_frame
{
  //! Header serialized before this frame body.
  frame_header header_;
  //! Owned payload and normalized model; sequence is not serialized.
  encoded_block block_;
  encoded_frame() = default;
  encoded_frame(encoded_frame &&) noexcept = default;
  auto operator=(encoded_frame &&) noexcept -> encoded_frame & = default;
  encoded_frame(encoded_frame const &) = delete;
  auto operator=(encoded_frame const &) -> encoded_frame & = delete;
  ~encoded_frame() = default;
};

inline auto validate_frame_header(frame_header const &header, std::size_t limit = max_frame_size) -> void
{
  if (header.kind_ == frame_kind::end) {
    if (header.uncompressed_size_ != 0 || header.payload_size_ != 0 || header.crc32_ != 0) {
      throw ::dacoexec::exception(::dacoexec::errc::invalid_frame, "Nonzero END fields");
    }
    return;
  }
  if (header.kind_ != frame_kind::raw && header.kind_ != frame_kind::rans && header.kind_ != frame_kind::tans
      && header.kind_ != frame_kind::rans4) {
    throw ::dacoexec::exception(::dacoexec::errc::invalid_frame, "Unknown frame type");
  }
  if (header.uncompressed_size_ == 0 || header.payload_size_ == 0 || header.uncompressed_size_ > max_frame_size
      || header.payload_size_ > max_frame_size) {
    throw ::dacoexec::exception(::dacoexec::errc::invalid_frame, "Invalid DAN1 frame size");
  }
  if (header.uncompressed_size_ > limit || header.payload_size_ > limit) {
    throw ::dacoexec::exception(::dacoexec::errc::output_limit_exceeded, "Frame exceeds configured size limit");
  }
  if ((header.kind_ == frame_kind::rans && header.payload_size_ < rans::state_bytes)
      || (header.kind_ == frame_kind::rans4 && header.payload_size_ < rans::interleaved_lanes * rans::state_bytes)) {
    throw ::dacoexec::exception(::dacoexec::errc::invalid_frame, "Truncated ANS state");
  }
  if (header.kind_ == frame_kind::tans && header.payload_size_ < tans::payload_prefix_size) {
    throw ::dacoexec::exception(::dacoexec::errc::invalid_frame, "Truncated tANS state and bit count");
  }
  if (header.kind_ == frame_kind::raw && header.payload_size_ != header.uncompressed_size_) {
    throw ::dacoexec::exception(::dacoexec::errc::invalid_frame, "Inconsistent RAW sizes");
  }
}

inline auto read_archive_header(std::span<std::byte const, archive_header_size> bytes) -> void
{
  if (!std::ranges::equal(bytes, archive_header_bytes)) {
    throw ::dacoexec::exception(::dacoexec::errc::invalid_archive, "Invalid DAN1 header");
  }
}

[[nodiscard]] inline auto read_frame_header(std::span<std::byte const, frame_header_size> bytes,
  std::size_t limit = max_frame_size) -> frame_header
{
  auto header = codec::decode_frame_header<frame_header>(bytes);
  validate_frame_header(header, limit);
  return header;
}

template<io::byte_output_sink S> inline auto write_archive_header(S &sink) -> void { sink.write(archive_header_bytes); }

template<io::byte_output_sink S> inline auto write_frame_header(S &sink, frame_header const &header) -> void
{
  validate_frame_header(header);
  sink.write(codec::encode_frame_header(header));
}

template<io::byte_output_sink S> inline auto write_frame(S &sink, encoded_frame const &frame) -> void
{
  validate_frame_header(frame.header_);
  if (frame.header_.kind_ == frame_kind::end) {
    throw ::dacoexec::exception(::dacoexec::errc::invalid_frame, "END has no data block");
  }
  auto const &block = frame.block_;
  if (block.payload_.size() != frame.header_.payload_size_
      || block.uncompressed_size_ != frame.header_.uncompressed_size_
      || block.encoding_ != (static_cast<block_encoding>(frame.header_.kind_))) {
    throw ::dacoexec::exception(::dacoexec::errc::invalid_frame, "Inconsistent encoded frame");
  }
  if ((block.encoding_ != block_encoding::raw) != block.model_.has_value()) {
    throw ::dacoexec::exception(::dacoexec::errc::invalid_frame, "Inconsistent ANS model metadata");
  }
  write_frame_header(sink, frame.header_);
  if (frame.header_.kind_ != frame_kind::raw) {
    if (!block.model_) { throw ::dacoexec::exception(::dacoexec::errc::invalid_frame, "Missing ANS model"); }
    constexpr auto max_metadata_size = ::dacoexec::detail::ans::metadata_prefix_size
                                       + (model::alphabet_size * ::dacoexec::detail::ans::metadata_entry_size);
    std::array<std::byte, max_metadata_size> metadata{};
    std::size_t position = 0;
    auto const append = [&metadata, &position](auto const &bytes) -> void {
      for (auto byte : bytes) { metadata.at(position++) = byte; }
    };
    metadata.at(position++) = static_cast<std::byte>(block.model_->precision_bits());
    auto const count =
      (::dacoexec::detail::ans::metadata_size(*block.model_) - ::dacoexec::detail::ans::metadata_prefix_size)
      / ::dacoexec::detail::ans::metadata_entry_size;
    append(dacoexec::detail::support::write_u16_le(static_cast<std::uint16_t>(count)));
    for (std::size_t symbol = 0; symbol < model::alphabet_size; ++symbol) {
      auto const frequency = block.model_->frequencies().at(symbol);
      if (frequency == 0) { continue; }
      metadata.at(position++) = static_cast<std::byte>(symbol);
      append(dacoexec::detail::support::write_u16_le(static_cast<std::uint16_t>(frequency - 1)));
    }
    sink.write(std::span<std::byte const>{ metadata }.first(position));
  }
  sink.write(block.payload_);
}
}// namespace dacoexec::detail::ans
#endif// DACOEXEC_ANS_FORMAT_HPP
