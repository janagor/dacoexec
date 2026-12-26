//! Bounded MSB-first fields, with zero padding in the last byte.
#ifndef DACOEXEC_CODEC_PACKED_OUTPUT_HPP
#define DACOEXEC_CODEC_PACKED_OUTPUT_HPP
#include <cstddef>
#include <cstdint>
#include <dacoexec/detail/support/byte.hpp>
#include <span>

namespace dacoexec::detail::codec {
struct packed_output
{
  std::span<std::byte> storage_;
  std::size_t written_ = 0;
  unsigned free_ = 0;

  // Exhaustion ends this candidate. No partial candidate is published.
  auto bit(bool one) noexcept -> bool
  {
    if (free_ == 0) {
      if (written_ == storage_.size()) { return false; }
      storage_.subspan(written_++).front() = std::byte{};
      free_ = support::bits_per_byte;
    }
    --free_;
    if (one) { storage_.first(written_).back() |= std::byte{ 1 } << free_; }
    return true;
  }

  template<unsigned width> auto field(std::uint32_t value) noexcept -> bool
  {
    static_assert(width > 0 && width <= sizeof(value) * support::bits_per_byte);
    for (unsigned left = width; left != 0; --left) {
      if (!bit(((value >> (left - 1U)) & 1U) != 0)) { return false; }
    }
    return true;
  }
};
}// namespace dacoexec::detail::codec
#endif
