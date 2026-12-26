//! Checked carry-safe byte range writer. A full bounded candidate selects RAW.
#ifndef DACOEXEC_ARITHMETIC_RANGE_WRITER_HPP
#define DACOEXEC_ARITHMETIC_RANGE_WRITER_HPP
#include <cstddef>
#include <cstdint>
#include <dacoexec/detail/arithmetic/range/parameters.hpp>
#include <dacoexec/result.hpp>
#include <limits>
#include <utility>
#include <vector>

namespace dacoexec::detail::arithmetic {
class range_writer
{
public:
  range_writer() = default;

  range_writer(std::vector<std::byte> buffer, std::size_t limit) : output_(std::move(buffer)), limit_(limit)
  {
    output_.clear();
    output_.reserve(limit);
  }

  [[nodiscard]] auto full() const noexcept -> bool { return output_.size() == limit_; }

  auto encode(std::uint32_t cumulative, std::uint32_t frequency, std::uint32_t total) -> result<void>
  {
    if (finished_) { return result<void>::fail({ errc::invalid_state, field::body }); }
    if (!valid_interval(cumulative, frequency, total)) {
      return result<void>::fail({ errc::invalid_argument, field::body });
    }
    auto const unit = range_ / total;
    low_ += std::uint64_t{ unit } * cumulative;
    range_ = unit * frequency;
    while (range_ < range_normalization) {
      range_ <<= range_byte_bits;
      shift_low();
    }

    return result<void>::success();
  }

  auto finish(std::vector<std::byte> &destination) -> result<void>
  {
    if (finished_) { return result<void>::fail({ errc::invalid_state, field::body }); }
    for (std::size_t index = 0; index < range_flush_bytes; ++index) { shift_low(); }
    finished_ = true;
    destination = std::move(output_);
    return result<void>::success();
  }

private:
  void shift_low()
  {
    auto const low = static_cast<std::uint32_t>(low_);
    auto const carry = static_cast<std::uint32_t>(low_ >> 32U);
    // A leading 0xFF is ambiguous until the next carry is known. Cache it and
    // propagate that carry through the entire pending run before emitting.
    if (low < (range_byte_mask << range_high_shift) || carry != 0) {
      auto byte = cache_;
      while (pending_ != 0) {
        if (!full()) { output_.push_back(static_cast<std::byte>((byte + carry) & range_byte_mask)); }
        byte = range_byte_mask;
        --pending_;
      }
      cache_ = low >> range_high_shift;
    }
    ++pending_;
    // Discard shifted-out high bits: they have already been cached above.
    low_ = (std::uint64_t{ low } << range_byte_bits) & range_initial;
  }

  std::uint64_t low_ = 0;
  std::uint32_t range_ = range_initial;
  std::uint32_t cache_ = 0;
  std::size_t pending_ = 1;

  std::vector<std::byte> output_;
  std::size_t limit_ = std::numeric_limits<std::size_t>::max();
  bool finished_ = false;
};
}// namespace dacoexec::detail::arithmetic
#endif
