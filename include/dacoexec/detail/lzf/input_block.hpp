//! One LZF control, extension, offset or expansion per transition.
#ifndef DACOEXEC_DETAIL_LZF_INPUT_BLOCK_HPP
#define DACOEXEC_DETAIL_LZF_INPUT_BLOCK_HPP
#include <cstddef>
#include <cstdint>
#include <dacoexec/detail/codec/step.hpp>
#include <dacoexec/detail/codec/step_decoder.hpp>
#include <dacoexec/detail/lz/expansion.hpp>
#include <dacoexec/detail/lz/raw_block.hpp>
#include <dacoexec/detail/lzf/format.hpp>
#include <dacoexec/result.hpp>

namespace dacoexec::detail::lzf {
struct limits
{
  std::size_t expected_size_ = 0;
  std::size_t max_input_bytes_ = 2 * lz::default_block_size;
  std::size_t max_output_bytes_ = lz::default_block_size;

  [[nodiscard]] constexpr auto capacity() const noexcept -> std::size_t { return expected_size_; }
};

class input_block
{
  enum class stage : std::uint8_t { control, extension, offset };
  stage next_ = stage::control;
  std::size_t length_ = 0;
  std::size_t high_ = 0;
  std::uint64_t position_ = 0;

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
    case stage::control:
      position_ = start;
      if (value < literal_limit) {
        if (value >= plain.available()) {
          return result<void>::fail({ errc::invalid_payload, field::literal_length, start });
        }
        plain.reserve(progress, value + 1);
      } else {
        length_ = value >> length_shift;
        high_ = (value & (literal_limit - 1)) << low_bits;
        next_ = length_ == extended ? stage::extension : stage::offset;
      }
      break;
    case stage::extension:
      length_ += value;
      next_ = stage::offset;
      break;
    case stage::offset: {
      auto const distance = high_ + value + 1;
      if (distance > plain.produced_) {
        return result<void>::fail({ errc::invalid_payload, field::match_distance, position_ });
      }
      if (length_ + 2 > plain.available()) {
        return result<void>::fail({ errc::invalid_payload, field::match_length, position_ });
      }
      plain.reserve(progress, length_ + 2, distance);
      next_ = stage::control;
      break;
    }
    }
    return result<void>::success();
  }

  [[nodiscard]] auto finish(lz::expansion const &plain, std::uint64_t end) const noexcept -> result<void>
  {
    if (plain.remaining_ != 0) { return result<void>::fail({ errc::truncated_input, field::body, end }); }
    if (next_ != stage::control) {
      return result<void>::fail(
        { errc::truncated_input, next_ == stage::offset ? field::match_distance : field::match_length, end });
    }
    if (plain.available() != 0) { return result<void>::fail({ errc::invalid_payload, field::plain_size, end }); }
    return result<void>::success();
  }
};

using input_decoder = codec::step_decoder<lz::raw_block<input_block, limits>>;
}// namespace dacoexec::detail::lzf
#endif
