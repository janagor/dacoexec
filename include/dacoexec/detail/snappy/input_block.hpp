//! Incremental Snappy literals and copy fields.
#ifndef DACOEXEC_DETAIL_SNAPPY_INPUT_BLOCK_HPP
#define DACOEXEC_DETAIL_SNAPPY_INPUT_BLOCK_HPP
#include <cstddef>
#include <cstdint>
#include <dacoexec/detail/codec/step.hpp>
#include <dacoexec/detail/codec/step_decoder.hpp>
#include <dacoexec/detail/lz/expansion.hpp>
#include <dacoexec/detail/lz/raw_block.hpp>
#include <dacoexec/detail/snappy/format.hpp>
#include <dacoexec/detail/snappy/prefix.hpp>
#include <dacoexec/detail/support/byte.hpp>
#include <dacoexec/result.hpp>
#include <limits>

namespace dacoexec::detail::snappy {
template<std::uint32_t maximum = std::numeric_limits<std::uint32_t>::max()> class input_block
{
  using status = result<void>;
  enum class stage : std::uint8_t { size, tag, literal, offset };
  stage next_ = stage::size;
  length_prefix prefix_{};
  std::uint64_t start_ = 0;
  std::uint64_t tag_ = 0;
  std::uint32_t value_ = 0;
  unsigned shift_ = 0;
  unsigned width_ = 0;
  std::size_t length_ = 0;

  // NOLINTNEXTLINE(bugprone-easily-swappable-parameters) The wire byte and its bit position have different widths.
  auto size(lz::expansion &plain, std::uint32_t value, std::uint64_t position) noexcept -> status
  {
    if (prefix_.shift_ == 0) { start_ = position; }
    auto const parsed = prefix_.append(value, start_);
    if (!parsed.has_value() || !prefix_.complete_) { return parsed; }
    if (prefix_.value_ > maximum) { return status::fail({ errc::invalid_payload, field::plain_size, start_ }); }
    if (prefix_.value_ > plain.available()) {
      return status::fail({ errc::output_limit_exceeded, field::plain_size, start_ });
    }
    plain.bytes_ = plain.bytes_.first(prefix_.value_);
    next_ = stage::tag;
    return status::success();
  }

  auto literal(lz::expansion &plain, decode_progress &progress, std::uint32_t last) noexcept -> status
  {
    if (last >= plain.available()) { return status::fail({ errc::invalid_payload, field::literal_length, tag_ }); }
    plain.reserve(progress, static_cast<std::size_t>(last) + 1);
    next_ = stage::tag;
    return status::success();
  }

  auto tag(lz::expansion &plain, decode_progress &progress, std::uint32_t value) noexcept -> status
  {
    if (plain.available() == 0) { return status::fail({ errc::invalid_payload, field::end_of_stream, tag_ }); }
    auto const kind = value & tag_mask;
    auto const code = value >> tag_bits;
    shift_ = 0;
    value_ = 0;
    if (kind == 0) {
      if (code < short_literal) { return literal(plain, progress, code); }
      width_ = code - short_literal + 1;
      next_ = stage::literal;
    } else {
      next_ = stage::offset;
      if (kind == 1) {
        constexpr unsigned mask = (1U << length_bits) - 1;
        length_ = min_match + (code & mask);
        width_ = 1;
        value_ = (code >> length_bits) << support::bits_per_byte;
      } else {
        length_ = code + 1;
        width_ = kind == 2 ? 2U : 4U;
      }
    }
    return status::success();
  }

public:
  auto advance(codec::step_io &pages, lz::expansion &plain) noexcept -> status
  {
    if (plain.remaining_ != 0) { return plain.expand(pages); }
    auto &progress = pages.state_.progress_;
    auto const position = progress.bit_offset_;
    auto const byte = std::to_integer<std::uint32_t>(pages.input_.front());
    auto const moved = pages.consume(1);
    if (!moved.has_value()) { return moved; }
    if (next_ == stage::size) { return size(plain, byte, position); }
    if (next_ == stage::tag) {
      tag_ = position;
      return tag(plain, progress, byte);
    }
    value_ |= byte << shift_;
    shift_ += support::bits_per_byte;
    if (--width_ != 0) { return status::success(); }
    if (next_ == stage::literal) { return literal(plain, progress, value_); }
    if (value_ == 0 || value_ > plain.produced_) {
      return status::fail({ errc::invalid_payload, field::match_distance, tag_ });
    }
    if (length_ > plain.available()) { return status::fail({ errc::invalid_payload, field::match_length, tag_ }); }
    plain.reserve(progress, length_, value_);
    next_ = stage::tag;
    return status::success();
  }

  [[nodiscard]] auto finish(lz::expansion const &plain, std::uint64_t position) const noexcept -> status
  {
    if (plain.remaining_ != 0) { return status::fail({ errc::truncated_input, field::body, position }); }
    if (next_ == stage::tag && plain.available() == 0) { return status::success(); }
    auto missing = field::packet;
    if (next_ == stage::size) { missing = field::plain_size; }
    if (next_ == stage::literal) { missing = field::literal_length; }
    if (next_ == stage::offset) { missing = field::match_distance; }
    return status::fail({ errc::truncated_input, missing, position });
  }
};

using raw_decoder = codec::step_decoder<lz::raw_block<input_block<>, lz::block_limits>>;
}// namespace dacoexec::detail::snappy
#endif
