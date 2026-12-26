//! Snappy framing. Only complete CRC-checked chunks reach the output.
#ifndef DACOEXEC_DETAIL_SNAPPY_INPUT_STREAM_HPP
#define DACOEXEC_DETAIL_SNAPPY_INPUT_STREAM_HPP
#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <dacoexec/detail/codec/count.hpp>
#include <dacoexec/detail/codec/step.hpp>
#include <dacoexec/detail/codec/step_decoder.hpp>
#include <dacoexec/detail/lz/framing.hpp>
#include <dacoexec/detail/snappy/format.hpp>
#include <dacoexec/detail/snappy/frame_format.hpp>
#include <dacoexec/detail/snappy/input_block.hpp>
#include <dacoexec/detail/support/byte.hpp>
#include <dacoexec/detail/support/endian.hpp>
#include <dacoexec/result.hpp>
#include <limits>
#include <span>

namespace dacoexec::detail::snappy {
struct limits
{
  std::uint64_t max_output_bytes_ = std::numeric_limits<std::uint64_t>::max();
};

class input_stream
{
  using status = result<void>;
  using outcome = codec::step_result;
  enum class stage : std::uint8_t { header, signature, skip, checksum, body, verify, drain };
  static constexpr auto width = sizeof(std::uint32_t);
  stage next_ = stage::header;
  std::uint64_t limit_ = 0;
  std::span<std::byte> scratch_;
  lz::header_bytes<width> fields_{};
  std::size_t remaining_ = 0;
  lz::payload<input_block<chunk_limit>> chunk_{};
  std::uint32_t expected_ = 0;
  chunk_crc crc_{};
  std::size_t checked_ = 0;

  auto header(decode_progress &progress, std::uint32_t value) noexcept -> status
  {
    auto const type = static_cast<std::uint8_t>(value);
    auto const size = value >> support::bits_per_byte;
    auto const position = fields_.position_ + support::bits_per_byte;
    if (type == identifier) {
      if (size != magic.size()) { return status::fail({ errc::invalid_archive, field::payload_size, position }); }
      remaining_ = magic.size();
      next_ = stage::signature;
      return status::success();
    }
    if (progress.frames_ == 0) { return status::fail({ errc::invalid_archive, field::signature, fields_.position_ }); }
    if (type >= skippable) {
      remaining_ = size;
      next_ = size == 0 ? stage::header : stage::skip;
      return status::success();
    }
    if (type != compressed && type != stored) {
      return status::fail({ errc::unsupported_coder, field::frame_tag, fields_.position_ });
    }
    // A single plaintext byte can cost five literal header bytes plus the literal.
    constexpr auto largest = max_prefix + ((max_prefix + 1) * chunk_limit);
    if (size < width || size - width > (type == stored ? chunk_limit : largest)) {
      return status::fail({ errc::invalid_payload, field::payload_size, position });
    }
    auto const bound = std::min<std::uint64_t>(limit_ - progress.reserved_bytes_, chunk_limit);
    chunk_ = {};
    chunk_.plain_.bytes_ = scratch_.first(static_cast<std::size_t>(bound));
    chunk_.left_ = size - width;
    chunk_.stored_ = type == stored;
    if (chunk_.stored_) {
      if (chunk_.left_ > bound) { return status::fail({ errc::output_limit_exceeded, field::payload_size, position }); }
      chunk_.plain_.reserve(progress, chunk_.left_);
    }
    next_ = stage::checksum;
    return status::success();
  }

  auto accept_word(codec::step_io &pages) noexcept -> status
  {
    auto const moved = fields_.take(pages, width);
    if (!moved.has_value() || fields_.filled_ != width) { return moved; }
    fields_.filled_ = 0;
    auto const value = support::read_u32_le(fields_.bytes_);
    if (next_ == stage::header) { return header(pages.state_.progress_, value); }
    expected_ = value;
    crc_ = {};
    checked_ = 0;
    next_ = stage::body;
    return status::success();
  }

  auto signature(codec::step_io &pages) noexcept -> status
  {
    auto const position = pages.state_.progress_.bit_offset_;
    auto const value = pages.input_.front();
    auto const moved = pages.consume(1);
    if (!moved.has_value()) { return moved; }
    if (value != magic.at(magic.size() - remaining_)) {
      return status::fail({ errc::invalid_archive, field::signature, position });
    }
    if (--remaining_ == 0) {
      next_ = stage::header;
      return codec::advance_count(pages.state_.progress_.frames_, 1, field::frame_count);
    }
    return status::success();
  }

  auto verify(decode_progress &progress) noexcept -> status
  {
    auto const count = std::min(chunk_.plain_.produced_ - checked_, codec::step_slice);
    crc_.update(scratch_.subspan(checked_, count));
    checked_ += count;
    if (checked_ != chunk_.plain_.produced_) { return status::success(); }
    if (crc_.masked() != expected_) {
      return status::fail({ errc::checksum_mismatch, field::checksum, fields_.position_ });
    }
    next_ = stage::drain;
    progress.verified_bytes_ = progress.decoded_bytes_;
    return codec::advance_count(progress.blocks_, 1, field::block_count);
  }

  [[nodiscard]] auto missing() const noexcept -> dacoexec::field
  {
    if (next_ == stage::skip) { return field::extra; }
    if (next_ == stage::checksum) { return field::checksum; }
    if (next_ == stage::signature) { return field::signature; }
    return fields_.filled_ == 0 ? field::frame_tag : field::payload_size;
  }

public:
  using limits_type = limits;

  [[nodiscard]] static constexpr auto workspace_size(limits options) noexcept -> std::size_t
  { return static_cast<std::size_t>(std::min<std::uint64_t>(options.max_output_bytes_, chunk_limit)); }

  auto start(limits options, std::span<std::byte> workspace) noexcept -> status
  {
    auto const size = workspace_size(options);
    if (workspace.size() < size) { return status::fail({ errc::capacity_exceeded, field::workspace }); }
    limit_ = options.max_output_bytes_;
    scratch_ = workspace.first(size);
    return status::success();
  }

  auto advance(codec::step_io &pages) noexcept -> outcome
  {
    if (next_ == stage::body) {
      if (chunk_.finished()) {
        next_ = stage::verify;
        return lz::transition(chunk_.finish(pages.state_.progress_.bit_offset_));
      }
      if (pages.input_.empty() && !chunk_.plain_.copying()) {
        return pages.missing(errc::truncated_input, field::body);
      }
      return lz::transition(chunk_.advance(pages));
    }
    if (next_ == stage::verify) { return lz::transition(verify(pages.state_.progress_)); }
    if (next_ == stage::drain) {
      if (chunk_.plain_.drained_ != chunk_.plain_.produced_) { return chunk_.plain_.drain(pages); }
      next_ = stage::header;
    }
    if (pages.input_.empty()) {
      if (next_ == stage::header && fields_.filled_ == 0 && pages.state_.progress_.frames_ != 0
          && pages.state_.final_) {
        return outcome::success(step_status::done);
      }
      return pages.missing(errc::truncated_input, missing());
    }
    if (next_ == stage::skip) {
      auto const count = std::min({ remaining_, pages.input_.size(), codec::step_slice });
      remaining_ -= count;
      if (remaining_ == 0) { next_ = stage::header; }
      return lz::transition(pages.consume(count));
    }
    return lz::transition(next_ == stage::signature ? signature(pages) : accept_word(pages));
  }
};

using stream_decoder = codec::step_decoder<input_stream>;
}// namespace dacoexec::detail::snappy
#endif
