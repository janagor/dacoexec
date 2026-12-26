//! Incremental LZ4 sequences. An input boundary after literals terminates the block.
#ifndef DACOEXEC_DETAIL_LZ4_INPUT_BLOCK_HPP
#define DACOEXEC_DETAIL_LZ4_INPUT_BLOCK_HPP
#include <cstddef>
#include <cstdint>
#include <dacoexec/detail/codec/step.hpp>
#include <dacoexec/detail/codec/step_decoder.hpp>
#include <dacoexec/detail/lz/expansion.hpp>
#include <dacoexec/detail/lz/raw_block.hpp>
#include <dacoexec/detail/lz4/format.hpp>
#include <dacoexec/detail/support/byte.hpp>
#include <dacoexec/result.hpp>

namespace dacoexec::detail::lz4 {
class input_block
{
  enum class stage : std::uint8_t { token, literals, low, high, match };
  stage next_ = stage::token;
  std::size_t literals_ = 0;
  std::size_t match_ = 0;
  std::size_t distance_ = 0;
  std::size_t last_match_ = 0;
  std::uint64_t token_bit_ = 0;
  std::uint64_t offset_bit_ = 0;

  auto length(lz::expansion &plain, decode_progress &progress, std::size_t extra, bool more) noexcept -> result<void>
  {
    auto const literal = next_ == stage::literals;
    auto &count = literal ? literals_ : match_;
    if (count > plain.available() || extra > plain.available() - count) {
      return result<void>::fail(
        { errc::output_limit_exceeded, literal ? field::literal_length : field::match_length, token_bit_ });
    }
    count += extra;
    if (!more) {
      if (!literal) { last_match_ = count; }
      plain.reserve(progress, count, literal ? 0 : distance_);
      next_ = literal ? stage::low : stage::token;
    }
    return result<void>::success();
  }

public:
  auto advance(codec::step_io &pages, lz::expansion &plain) noexcept -> result<void>
  {
    if (plain.remaining_ != 0) { return plain.expand(pages); }
    auto &progress = pages.state_.progress_;
    auto const start = progress.bit_offset_;
    auto const value = std::to_integer<std::size_t>(pages.input_.front());
    auto const moved = pages.consume(1);
    if (!moved.has_value()) { return moved; }
    switch (next_) {
    case stage::token:
      token_bit_ = start;
      literals_ = value >> nibble_bits;
      match_ = minimum_match + (value & saturated);
      next_ = stage::literals;
      return length(plain, progress, 0, literals_ == saturated);
    case stage::literals:
    case stage::match:
      return length(plain, progress, value, value == continuation);
    case stage::low:
      offset_bit_ = start;
      distance_ = value;
      next_ = stage::high;
      return result<void>::success();
    case stage::high:
      distance_ |= value << support::bits_per_byte;
      if (distance_ == 0
          || (distance_ > plain.produced_ && distance_ - plain.produced_ > plain.history_.bytes_.size())) {
        return result<void>::fail({ errc::invalid_payload, field::match_distance, offset_bit_ });
      }
      next_ = stage::match;
      return length(plain, progress, 0, match_ == minimum_match + saturated);
    }
    return result<void>::fail({ errc::invalid_state, field::session });
  }

  [[nodiscard]] auto finish(lz::expansion const &plain, std::uint64_t end) const noexcept -> result<void>
  {
    if (plain.remaining_ != 0) { return result<void>::fail({ errc::truncated_input, field::body, end }); }
    if (next_ != stage::low) {
      auto operation = field::literal_length;
      if (next_ == stage::high) { operation = field::match_distance; }
      if (next_ == stage::match) { operation = field::match_length; }
      return result<void>::fail({ errc::truncated_input, operation, end });
    }
    if (last_match_ != 0 && (literals_ < last_literals || last_match_ + literals_ < match_margin)) {
      return result<void>::fail({ errc::invalid_payload, field::literal_length, token_bit_ });
    }
    return result<void>::success();
  }
};

using raw_decoder = codec::step_decoder<lz::raw_block<input_block, lz::block_limits>>;
}// namespace dacoexec::detail::lz4
#endif
