//! \file
//! Integer binary arithmetic encoder; see docs/binary-arithmetic-coding.md.
#ifndef DACOEXEC_ARITHMETIC_BINARY_WRITER_HPP
#define DACOEXEC_ARITHMETIC_BINARY_WRITER_HPP

#include <cstddef>
#include <cstdint>
#include <dacoexec/detail/arithmetic/binary/parameters.hpp>
#include <dacoexec/detail/support/byte.hpp>
#include <dacoexec/result.hpp>
#include <limits>
#include <utility>
#include <vector>

namespace dacoexec::detail::arithmetic {
class binary_writer
{
public:
  binary_writer() = default;

  binary_writer(std::vector<std::byte> storage, std::size_t limit) : output_(std::move(storage)), limit_(limit)
  {
    output_.clear();
    output_.reserve(limit);
  }

  [[nodiscard]] auto full() const noexcept -> bool { return output_.size() == limit_ && used_bits_ == 0; }

  //! Models may vary between calls; encoder and decoder must use identical ones.
  auto encode(bool bit, binary_model const &probabilities) -> result<void>
  {
    if (finished_) { return result<void>::fail({ errc::invalid_state, field::body }); }
    if (!probabilities.valid()) { return result<void>::fail({ errc::invalid_argument, field::normalized_counts }); }
    auto const split = interval_split(low_, high_, probabilities);
    if (bit) {
      low_ = split;
    } else {
      high_ = split - 1;
    }
    for (;;) {
      if (high_ < binary_half) {
        emit_with_pending(false);// E1: common leading zero.
      } else if (low_ >= binary_half) {
        emit_with_pending(true);// E2: common leading one.
        low_ -= binary_half;
        high_ -= binary_half;
      } else if (low_ >= binary_quarter && high_ < binary_three_quarters) {
        if (!add_pending()) {
          return result<void>::fail({ errc::numeric_overflow, field::body });
        }// E3: postpone the ambiguous bit and its complement.
        low_ -= binary_quarter;
        high_ -= binary_quarter;
      } else {
        break;
      }
      low_ <<= 1U;
      high_ = (high_ << 1U) | 1U;
    }
    return result<void>::success();
  }

  //! Emit the terminating decision and deferred complements, 30 zero guard
  //! bits, then zero padding to a byte boundary. May be called exactly once.
  auto finish(std::vector<std::byte> &destination) -> result<void>
  {
    if (finished_) { return result<void>::fail({ errc::invalid_state, field::body }); }
    if (!add_pending()) { return result<void>::fail({ errc::numeric_overflow, field::body }); }
    emit_with_pending(low_ >= binary_quarter);
    for (unsigned index = 0; index < binary_state_bits - 2; ++index) { write_bit(false); }
    while (used_bits_ != 0) { write_bit(false); }
    finished_ = true;
    destination = std::move(output_);
    return result<void>::success();
  }

private:
  auto add_pending() noexcept -> bool
  {
    if (pending_bits_ == std::numeric_limits<std::uint64_t>::max()) { return false; }
    ++pending_bits_;
    return true;
  }

  void write_bit(bool bit)
  {
    if (full()) { return; }
    if (used_bits_ == 0) { output_.push_back(std::byte{ 0 }); }
    if (bit) { output_.back() |= static_cast<std::byte>(1U << (support::bits_per_byte - 1 - used_bits_)); }
    used_bits_ = (used_bits_ + 1) % support::bits_per_byte;
  }

  void emit_with_pending(bool bit)
  {
    write_bit(bit);
    while (pending_bits_ != 0 && !full()) {
      write_bit(!bit);
      --pending_bits_;
    }
  }

  std::uint32_t low_ = 0;
  std::uint32_t high_ = binary_initial_high;
  std::uint64_t pending_bits_ = 0;
  std::vector<std::byte> output_;
  std::size_t limit_ = std::numeric_limits<std::size_t>::max();
  unsigned used_bits_ = 0;
  bool finished_ = false;
};
}// namespace dacoexec::detail::arithmetic
#endif// DACOEXEC_ARITHMETIC_BINARY_WRITER_HPP
