//! Incremental unsigned range code. All wire input enters via feed.
#ifndef DACOEXEC_ARITHMETIC_RANGE_CODE_HPP
#define DACOEXEC_ARITHMETIC_RANGE_CODE_HPP
#include <cstddef>
#include <cstdint>
#include <dacoexec/detail/arithmetic/range/parameters.hpp>
#include <dacoexec/result.hpp>

namespace dacoexec::detail::arithmetic {
struct wire_position
{
  std::uint64_t bit_;
};

class range_code
{
  std::size_t initial_ = range_flush_bytes;
  std::uint32_t range_ = range_initial;
  std::uint32_t code_ = 0;

public:
  [[nodiscard]] auto needs_byte() const noexcept -> bool { return initial_ != 0 || range_ < range_normalization; }

  auto feed(std::byte value, std::uint64_t position) noexcept -> result<void>
  {
    if (initial_ != 0) {
      if (initial_ == range_flush_bytes && value != std::byte{}) {
        return result<void>::fail({ errc::invalid_payload, field::body, position });
      }
      --initial_;
    } else if (range_ < range_normalization) {
      range_ <<= range_byte_bits;
    } else {
      return result<void>::fail({ errc::invalid_state, field::body, position });
    }
    code_ = (code_ << range_byte_bits) | std::to_integer<std::uint32_t>(value);
    if (code_ >= range_) { return result<void>::fail({ errc::invalid_payload, field::body, position }); }
    return result<void>::success();
  }

  [[nodiscard]] auto cumulative(std::uint32_t total, wire_position position) const noexcept -> result<std::uint32_t>
  {
    using outcome = result<std::uint32_t>;
    if (needs_byte() || !valid_total(total)) {
      return outcome::fail({ errc::invalid_argument, field::body, position.bit_ });
    }
    auto const slot = code_ / (range_ / total);
    if (slot >= total) { return outcome::fail({ errc::invalid_payload, field::body, position.bit_ }); }
    return outcome::success(slot);
  }

  auto select(std::uint32_t lower, std::uint32_t frequency, std::uint32_t total, wire_position position) noexcept
    -> result<void>
  {
    if (needs_byte() || !valid_interval(lower, frequency, total)) {
      return result<void>::fail({ errc::invalid_argument, field::body, position.bit_ });
    }
    auto const unit = range_ / total;
    auto const start = unit * lower;
    auto const size = unit * frequency;
    if (code_ < start || code_ - start >= size) {
      return result<void>::fail({ errc::invalid_payload, field::body, position.bit_ });
    }
    code_ -= start;
    range_ = size;
    return result<void>::success();
  }

  [[nodiscard]] auto finish(std::size_t remaining, wire_position position) const noexcept -> result<void>
  {
    if (needs_byte() || remaining != 0 || code_ != 0) {
      return result<void>::fail({ errc::invalid_payload, field::body, position.bit_ });
    }
    return result<void>::success();
  }
};
}// namespace dacoexec::detail::arithmetic
#endif
