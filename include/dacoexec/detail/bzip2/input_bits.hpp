//! BZh fields are MSB first. Preserve an unfinished field across pages.
#ifndef DACOEXEC_DETAIL_BZIP2_INPUT_BITS_HPP
#define DACOEXEC_DETAIL_BZIP2_INPUT_BITS_HPP
#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <dacoexec/decoder.hpp>
#include <dacoexec/detail/codec/count.hpp>
#include <dacoexec/detail/codec/step.hpp>
#include <dacoexec/detail/support/byte.hpp>
#include <dacoexec/result.hpp>

namespace dacoexec::detail::bzip2 {
struct request
{
  unsigned width_;
  field operation_;
};

class input_bits
{
  unsigned buffer_ = 0;
  unsigned pending_ = 0;
  unsigned filled_ = 0;
  std::uint64_t position_ = 0;
  std::uint64_t value_ = 0;

public:
  [[nodiscard]] auto start() const noexcept -> std::uint64_t { return position_; }

  [[nodiscard]] auto value() const noexcept -> std::uint64_t { return value_; }

  [[nodiscard]] auto pending() const noexcept -> unsigned { return pending_; }

  // At most 48 bits per BZh field. Stop at the last interpreted bit even
  // if the remaining bits of the same byte belong to a different field.
  auto take(codec::step_io &pages, request wanted) noexcept -> codec::step_result
  {
    auto &cursor = pages.state_.progress_.bit_offset_;
    if (filled_ == 0) {
      position_ = cursor;
      value_ = 0;
    }
    while (filled_ < wanted.width_) {
      if (pending_ == 0) {
        if (pages.input_.empty()) { return pages.missing(errc::truncated_input, wanted.operation_); }
        buffer_ = std::to_integer<unsigned>(pages.input_.front());
        auto const consumed = pages.consume(1, false);
        if (auto const *error = consumed.error_if()) { return codec::step_result::fail(*error); }
        pending_ = support::bits_per_byte;
      }
      auto const count = std::min(pending_, wanted.width_ - filled_);
      auto const moved = codec::advance_count(cursor, count, field::input);
      if (auto const *error = moved.error_if()) { return codec::step_result::fail(*error); }
      pending_ -= count;
      filled_ += count;
      value_ = (value_ << count) | ((buffer_ >> pending_) & ((1U << count) - 1));
    }
    filled_ = 0;
    return codec::step_result::success(step_status::yielded);
  }
};
}// namespace dacoexec::detail::bzip2
#endif
