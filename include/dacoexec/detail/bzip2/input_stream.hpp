//! Strict concatenated BZh members. Verify a block before replaying its runs to the caller.
#ifndef DACOEXEC_DETAIL_BZIP2_INPUT_STREAM_HPP
#define DACOEXEC_DETAIL_BZIP2_INPUT_STREAM_HPP
#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <dacoexec/decoder.hpp>
#include <dacoexec/detail/bzip2/common.hpp>
#include <dacoexec/detail/bzip2/format.hpp>
#include <dacoexec/detail/bzip2/forward.hpp>
#include <dacoexec/detail/bzip2/input_bits.hpp>
#include <dacoexec/detail/bzip2/input_block.hpp>
#include <dacoexec/detail/codec/count.hpp>
#include <dacoexec/detail/codec/step.hpp>
#include <dacoexec/detail/codec/step_decoder.hpp>
#include <dacoexec/detail/support/byte.hpp>
#include <dacoexec/result.hpp>
#include <limits>
#include <span>

namespace dacoexec::detail::bzip2 {
struct limits
{
  std::uint64_t max_output_bytes_ = std::numeric_limits<std::uint64_t>::max();
  std::size_t max_level_ = max_level;
};

class input_stream
{
  using outcome = codec::step_result;
  enum class stage : std::uint8_t {
    signature,
    level,
    marker,
    checksum,
    body,
    permutation,
    verify,
    drain,
    combined,
    padding
  };
  stage next_ = stage::signature;
  limits options_{};
  std::span<std::byte> scratch_;
  std::size_t capacity_ = 0;
  input_bits bits_;
  std::size_t header_ = 0;
  std::uint64_t crc_bit_ = 0;
  std::uint32_t expected_ = 0;
  std::uint32_t combined_ = 0;
  input_block block_;
  forward_walk walk_;
  block_crc crc_;
  run pending_{};

  [[nodiscard]] auto wanted() const noexcept -> request
  {
    switch (next_) {
    case stage::signature:
      return { .width_ = support::bits_per_byte, .operation_ = field::signature };
    case stage::level:
      return { .width_ = support::bits_per_byte, .operation_ = field::level };
    case stage::marker:
      return { .width_ = marker_bits, .operation_ = field::block_type };
    case stage::checksum:
      return { .width_ = crc_bits, .operation_ = field::checksum };
    case stage::combined:
      return { .width_ = crc_bits, .operation_ = field::combined_checksum };
    case stage::padding:
      return { .width_ = bits_.pending(), .operation_ = field::padding };
    default:
      return {};
    }
  }

  auto accept(decode_progress &progress) noexcept -> result<void>
  {
    using status = result<void>;
    auto const header_error = progress.members_ == 0 ? errc::invalid_archive : errc::invalid_payload;
    auto const value = bits_.value();
    auto const start = bits_.start();
    switch (next_) {
    case stage::signature: {
      constexpr std::array<unsigned, 3> magic{ 'B', 'Z', 'h' };
      if (value != magic.at(header_)) { return status::fail({ header_error, field::signature, start }); }
      if (++header_ == magic.size()) { next_ = stage::level; }
      break;
    }
    case stage::level:
      if (value <= level_base || value > level_base + max_level) {
        return status::fail({ header_error, field::level, start });
      }
      if (value - level_base > options_.max_level_) {
        return status::fail({ errc::capacity_exceeded, field::level, start });
      }
      capacity_ = static_cast<unsigned>(value - level_base) * level_unit;
      combined_ = 0;
      next_ = stage::marker;
      break;
    case stage::marker:
      if (value == end_marker) {
        next_ = stage::combined;
      } else if (value == block_marker) {
        next_ = stage::checksum;
      } else {
        return status::fail({ errc::invalid_payload, field::block_type, start });
      }
      break;
    case stage::checksum:
      expected_ = static_cast<std::uint32_t>(value);
      crc_bit_ = start;
      block_.begin(scratch_, capacity_);
      next_ = stage::body;
      break;
    case stage::combined:
      if (value != combined_) { return status::fail({ errc::checksum_mismatch, field::combined_checksum, start }); }
      next_ = stage::padding;
      break;
    case stage::padding:
      if (value != 0) { return status::fail({ errc::invalid_payload, field::padding, start }); }
      header_ = 0;
      next_ = stage::signature;
      return codec::advance_count(progress.members_, 1, field::member_count);
    default:
      return status::fail({ errc::invalid_state, field::session });
    }
    return status::success();
  }

  auto verify(decode_progress &progress) noexcept -> outcome
  {
    auto const record = walk_.next(block_.body_bit());
    if (auto const *error = record.error_if()) { return outcome::fail(*error); }
    auto const [value, count] = *record.value_if();
    if (count > options_.max_output_bytes_ - progress.reserved_bytes_) {
      return outcome::fail({ errc::output_limit_exceeded, field::body, block_.body_bit() });
    }
    progress.reserved_bytes_ += count;
    crc_.append(value, count);
    progress.decoded_bytes_ += count;
    if (walk_.empty()) {
      if (crc_.value() != expected_) { return outcome::fail({ errc::checksum_mismatch, field::checksum, crc_bit_ }); }
      auto const moved = codec::advance_count(progress.blocks_, 1, field::block_count);
      if (auto const *error = moved.error_if()) { return outcome::fail(*error); }
      combined_ = combine(combined_, expected_);
      progress.verified_bytes_ = progress.decoded_bytes_;
      walk_.rewind(block_.primary());
      next_ = stage::drain;
    }
    return outcome::success(step_status::yielded);
  }

  auto drain(codec::step_io &pages) noexcept -> outcome
  {
    if (pages.output_.empty()) { return outcome::success(step_status::need_output); }
    if (pending_.count_ == 0) {
      auto const record = walk_.next(block_.body_bit());
      if (auto const *error = record.error_if()) { return outcome::fail(*error); }
      pending_ = *record.value_if();
    }
    auto const count = std::min(pending_.count_, pages.output_.size());
    std::ranges::fill(pages.output_.first(count), pending_.value_);
    pages.output_ = pages.output_.subspan(count);
    pages.state_.progress_.written_ += count;
    pages.state_.progress_.delivered_bytes_ += count;
    pending_.count_ -= count;
    if (pending_.count_ == 0 && walk_.empty()) { next_ = stage::marker; }
    return outcome::success(step_status::yielded);
  }

public:
  using limits_type = limits;

  [[nodiscard]] static constexpr auto workspace_size(limits options) noexcept -> std::size_t
  {
    if (options.max_level_ == 0 || options.max_level_ > max_level) { return 0; }
    auto const capacity = options.max_level_ * level_unit;
    return (capacity * (1 + sizeof(std::uint32_t))) + (capacity / group_size) + 1;
  }

  auto start(limits options, std::span<std::byte> workspace) noexcept -> result<void>
  {
    auto const size = workspace_size(options);
    if (size == 0) { return result<void>::fail({ errc::invalid_argument, field::limits }); }
    if (workspace.size() < size) { return result<void>::fail({ errc::capacity_exceeded, field::workspace }); }
    scratch_ = workspace.first(size);
    options_ = options;
    return result<void>::success();
  }

  auto advance(codec::step_io &pages) noexcept -> outcome
  {
    auto &progress = pages.state_.progress_;
    switch (next_) {
    case stage::body: {
      auto const status = block_.advance(bits_, pages);
      if (block_.complete()) {
        walk_.begin(block_.column(), scratch_.last(capacity_ * sizeof(std::uint32_t)));
        next_ = stage::permutation;
      }
      return status;
    }
    case stage::permutation:
      if (walk_.prepare()) {
        walk_.rewind(block_.primary());
        crc_ = {};
        next_ = stage::verify;
      }
      return outcome::success(step_status::yielded);
    case stage::verify:
      return verify(progress);
    case stage::drain:
      return drain(pages);
    case stage::signature:
      if (progress.members_ != 0 && header_ == 0 && pages.input_.empty() && pages.state_.final_) {
        return outcome::success(step_status::done);
      }
      break;
    default:
      break;
    }
    auto const moved = bits_.take(pages, wanted());
    if (!moved.has_value() || *moved.value_if() != step_status::yielded) { return moved; }
    auto const status = accept(progress);
    if (auto const *error = status.error_if()) { return outcome::fail(*error); }
    return moved;
  }
};

using stream_decoder = codec::step_decoder<input_stream>;
}// namespace dacoexec::detail::bzip2
#endif
