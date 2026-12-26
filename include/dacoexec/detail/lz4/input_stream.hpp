//! LZ4 frames. Hash compressed bytes as the parser consumes them.
#ifndef DACOEXEC_DETAIL_LZ4_INPUT_STREAM_HPP
#define DACOEXEC_DETAIL_LZ4_INPUT_STREAM_HPP
#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <dacoexec/detail/codec/count.hpp>
#include <dacoexec/detail/codec/step.hpp>
#include <dacoexec/detail/codec/step_decoder.hpp>
#include <dacoexec/detail/lz/framing.hpp>
#include <dacoexec/detail/lz4/format.hpp>
#include <dacoexec/detail/lz4/input_block.hpp>
#include <dacoexec/detail/lz4/input_descriptor.hpp>
#include <dacoexec/detail/lz4/xxh32.hpp>
#include <dacoexec/detail/support/endian.hpp>
#include <dacoexec/result.hpp>
#include <limits>
#include <span>

namespace dacoexec::detail::lz4 {
struct limits
{
  std::uint64_t max_output_bytes_ = std::numeric_limits<std::uint64_t>::max();
  std::size_t max_block_size_ = maxima.back();
};

class input_stream
{
  using status = result<void>;
  using outcome = codec::step_result;
  enum class stage : std::uint8_t {
    magic,
    skip_size,
    skip,
    fields,
    block_size,
    body,
    block_hash,
    account,
    drain,
    content_hash
  };
  static constexpr std::size_t word = sizeof(std::uint32_t);
  stage next_ = stage::magic;
  limits options_{};
  std::span<std::byte> scratch_;
  std::span<std::byte> ring_;
  std::size_t available_ = 0;
  std::size_t head_ = 0;
  std::size_t skip_ = 0;
  lz::header_bytes<sized_descriptor + 1> fields_{};
  descriptor header_{};
  std::uint64_t frame_start_ = 0;
  std::uint64_t size_bit_ = 0;
  lz::payload<input_block> block_{};
  xxh32 wire_hash_{};
  xxh32 content_hash_{};
  std::size_t accounted_ = 0;

  auto read_header(codec::step_io &pages) noexcept -> status
  {
    auto const size =
      fields_.filled_ < basic_descriptor
        ? basic_descriptor
        : ((fields_.bytes_.front() & content_size) == std::byte{} ? basic_descriptor : sized_descriptor) + 1;
    auto const moved = fields_.take(pages, size);
    if (!moved.has_value() || fields_.filled_ != size) { return moved; }
    auto const parsed = parse_descriptor(std::span(fields_.bytes_).first(size), fields_.position_);
    if (auto const *error = parsed.error_if()) {
      if (error->code_ == errc::truncated_input) { return status::success(); }
      return status::fail(*error);
    }
    header_ = *parsed.value_if();
    if (header_.maximum_ > options_.max_block_size_) {
      return status::fail({ errc::capacity_exceeded, field::window, fields_.position_ + support::bits_per_byte });
    }
    frame_start_ = pages.state_.progress_.decoded_bytes_;
    size_bit_ = fields_.position_ + (basic_descriptor * support::bits_per_byte);
    if (header_.size_ && *header_.size_ > options_.max_output_bytes_ - frame_start_) {
      return status::fail({ errc::output_limit_exceeded, field::plain_size, size_bit_ });
    }
    head_ = 0;
    available_ = 0;
    content_hash_ = {};
    fields_.filled_ = 0;
    next_ = stage::block_size;
    return status::success();
  }

  auto finish_frame(decode_progress &progress) noexcept -> status
  {
    if (header_.has(content_check) && progress.verified_bytes_ == frame_start_) {
      progress.verified_bytes_ = progress.decoded_bytes_;
    }
    next_ = stage::magic;
    return codec::advance_count(progress.frames_, 1, field::frame_count);
  }

  auto begin_block(decode_progress &progress, std::uint32_t value) noexcept -> status
  {
    if (value == 0) {
      if (header_.size_ && progress.decoded_bytes_ - frame_start_ != *header_.size_) {
        return status::fail({ errc::invalid_payload, field::plain_size, size_bit_ });
      }
      if (!header_.has(content_check)) { return finish_frame(progress); }
      next_ = stage::content_hash;
      return status::success();
    }
    auto const size = value & ~stored_flag;
    if (size > header_.maximum_) {
      return status::fail({ errc::invalid_payload, field::payload_size, fields_.position_ });
    }
    auto const remaining = options_.max_output_bytes_ - progress.reserved_bytes_;
    auto const bound = static_cast<std::size_t>(std::min<std::uint64_t>(remaining, header_.maximum_));
    block_ = {};
    block_.left_ = size;
    block_.stored_ = (value & stored_flag) != 0;
    block_.plain_.bytes_ = scratch_.first(bound);
    block_.plain_.history_ = { .bytes_ = ring_.first(available_), .oldest_ = available_ == window ? head_ : 0 };
    if (block_.stored_) {
      if (size > bound) {
        return status::fail({ errc::output_limit_exceeded, field::payload_size, fields_.position_ });
      }
      block_.plain_.reserve(progress, size);
    }
    wire_hash_ = {};
    accounted_ = 0;
    next_ = stage::body;
    return status::success();
  }

  auto accept_word(codec::step_io &pages) noexcept -> status
  {
    auto const moved = fields_.take(pages, word);
    if (!moved.has_value() || fields_.filled_ != word) { return moved; }
    fields_.filled_ = 0;
    auto const value = support::read_u32_le(std::span(fields_.bytes_).first<word>());
    auto &progress = pages.state_.progress_;
    switch (next_) {
    case stage::magic:
      if (value == frame_magic) {
        next_ = stage::fields;
      } else if ((value & skip_mask) == skip_magic) {
        next_ = stage::skip_size;
      } else {
        return status::fail({ progress.frames_ == 0 ? errc::invalid_archive : errc::invalid_payload,
          field::signature,
          fields_.position_ });
      }
      break;
    case stage::skip_size:
      skip_ = value;
      next_ = skip_ == 0 ? stage::magic : stage::skip;
      break;
    case stage::block_size:
      return begin_block(progress, value);
    case stage::block_hash:
      if (value != wire_hash_.digest()) {
        return status::fail({ errc::checksum_mismatch, field::checksum, fields_.position_ });
      }
      next_ = stage::account;
      break;
    case stage::content_hash:
      if (value != content_hash_.digest()) {
        return status::fail({ errc::checksum_mismatch, field::checksum, fields_.position_ });
      }
      return finish_frame(progress);
    default:
      return status::fail({ errc::invalid_state, field::session });
    }
    return status::success();
  }

  auto body(codec::step_io &pages) noexcept -> outcome
  {
    if (block_.finished()) {
      next_ = header_.has(block_check) ? stage::block_hash : stage::account;
      return lz::transition(block_.finish(pages.state_.progress_.bit_offset_));
    }
    if (pages.input_.empty() && !block_.plain_.copying()) { return pages.missing(errc::truncated_input, field::body); }
    auto const offered = pages.input_;
    auto const parsed = block_.advance(pages);
    if (auto const *error = parsed.error_if()) {
      if (error->code_ == errc::output_limit_exceeded && block_.plain_.bytes_.size() == header_.maximum_) {
        return outcome::fail({ errc::invalid_payload, error->field_, error->bit_offset_ });
      }
      return outcome::fail(*error);
    }
    if (header_.has(block_check)) { wire_hash_.update(offered.first(offered.size() - pages.input_.size())); }
    return outcome::success(step_status::yielded);
  }

  auto account(decode_progress &progress) noexcept -> status
  {
    if (header_.size_ && progress.decoded_bytes_ - frame_start_ > *header_.size_) {
      return status::fail({ errc::invalid_payload, field::plain_size, size_bit_ });
    }
    auto const plain = scratch_.first(block_.plain_.produced_);
    auto const count = std::min(codec::step_slice, plain.size() - accounted_);
    auto const part = plain.subspan(accounted_, count);
    if (header_.has(content_check)) { content_hash_.update(part); }
    if (!header_.has(independent)) {
      auto const first = std::min(count, window - head_);
      std::ranges::copy(part.first(first), ring_.subspan(head_).begin());
      std::ranges::copy(part.subspan(first), ring_.begin());
      head_ = (head_ + count) % window;
      available_ = std::min(window, available_ + count);
    }
    accounted_ += count;
    if (accounted_ == plain.size()) {
      if (header_.has(block_check) && progress.verified_bytes_ == progress.decoded_bytes_ - plain.size()) {
        progress.verified_bytes_ = progress.decoded_bytes_;
      }
      next_ = stage::drain;
      return codec::advance_count(progress.blocks_, 1, field::block_count);
    }
    return status::success();
  }

  [[nodiscard]] auto missing() const noexcept -> field
  {
    switch (next_) {
    case stage::magic:
      return field::signature;
    case stage::skip:
      return field::extra;
    case stage::fields: {
      auto const parsed = parse_descriptor(std::span(fields_.bytes_).first(fields_.filled_), fields_.position_);
      return parsed.error_if() != nullptr ? parsed.error_if()->field_ : field::header_checksum;
    }
    case stage::block_hash:
    case stage::content_hash:
      return field::checksum;
    default:
      return field::payload_size;
    }
  }

public:
  using limits_type = limits;

  [[nodiscard]] static constexpr auto workspace_size(limits options) noexcept -> std::size_t
  {
    if (options.max_block_size_ == 0 || options.max_block_size_ > maxima.back()) { return 0; }
    return options.max_block_size_ + window;
  }

  auto start(limits options, std::span<std::byte> workspace) noexcept -> status
  {
    options_ = options;
    auto const size = workspace_size(options);
    if (size == 0) { return status::fail({ errc::invalid_argument, field::limits }); }
    if (workspace.size() < size) { return status::fail({ errc::capacity_exceeded, field::workspace }); }
    scratch_ = workspace.first(options.max_block_size_);
    ring_ = workspace.subspan(options.max_block_size_, window);
    return status::success();
  }

  auto advance(codec::step_io &pages) noexcept -> outcome
  {
    if (next_ == stage::body) { return body(pages); }
    if (next_ == stage::account) { return lz::transition(account(pages.state_.progress_)); }
    if (next_ == stage::drain) {
      if (block_.plain_.drained_ != block_.plain_.produced_) { return block_.plain_.drain(pages); }
      next_ = stage::block_size;
    }
    if (pages.input_.empty()) {
      if (next_ == stage::magic && fields_.filled_ == 0 && pages.state_.progress_.frames_ != 0 && pages.state_.final_) {
        return outcome::success(step_status::done);
      }
      return pages.missing(errc::truncated_input, missing());
    }
    if (next_ == stage::skip) {
      auto const count = std::min({ skip_, pages.input_.size(), codec::step_slice });
      skip_ -= count;
      if (skip_ == 0) { next_ = stage::magic; }
      return lz::transition(pages.consume(count));
    }
    return lz::transition(next_ == stage::fields ? read_header(pages) : accept_word(pages));
  }
};

using stream_decoder = codec::step_decoder<input_stream>;
}// namespace dacoexec::detail::lz4
#endif
