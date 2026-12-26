//! Bounded page of MSB-first fields. Preserve a partial byte across block boundaries.
#ifndef DACOEXEC_DETAIL_BZIP2_OUTPUT_BITS_HPP
#define DACOEXEC_DETAIL_BZIP2_OUTPUT_BITS_HPP
#include <array>
#include <cstddef>
#include <cstdint>
#include <dacoexec/detail/bzip2/format.hpp>
#include <dacoexec/detail/support/byte.hpp>
#include <dacoexec/result.hpp>
#include <span>

namespace dacoexec::detail::bzip2 {
template<class Output> class output_bits
{
  static constexpr std::size_t page_size = 4096;
  Output output_;
  std::array<std::byte, page_size> page_{};
  std::size_t used_ = 0;
  std::uint64_t buffer_ = 0;
  unsigned pending_ = 0;
  result<void> status_ = result<void>::success();

public:
  explicit output_bits(Output output) : output_(output) {}

  [[nodiscard]] auto status() const noexcept -> result<void> { return status_; }

  auto flush() -> result<void>
  {
    if (status_.has_value() && used_ != 0) {
      status_ = output_.write(std::span(page_).first(used_));
      used_ = 0;
    }
    return status_;
  }

  // Failures are sticky. No later field, flush or finish retries the sink.
  void write(std::uint64_t value, unsigned width)
  {
    if (!status_.has_value()) { return; }
    if (width > marker_bits || value >= (std::uint64_t{ 1 } << width)) {
      status_ = result<void>::fail({ errc::invalid_argument, field::body });
      return;
    }
    buffer_ = (buffer_ << width) | value;
    pending_ += width;
    while (pending_ >= support::bits_per_byte) {
      pending_ -= support::bits_per_byte;
      page_.at(used_++) = static_cast<std::byte>(buffer_ >> pending_);
      if (used_ == page_size && !flush().has_value()) { return; }
    }
  }

  auto finish() -> result<void>
  {
    if (pending_ != 0) { write(0, support::bits_per_byte - pending_); }
    return flush();
  }
};
}// namespace dacoexec::detail::bzip2
#endif
