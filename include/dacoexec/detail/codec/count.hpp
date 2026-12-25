//! Checked cumulative arithmetic. Leave the last valid position intact on failure.
#ifndef DACOEXEC_CODEC_COUNT_HPP
#define DACOEXEC_CODEC_COUNT_HPP

#include <cstdint>
#include <dacoexec/detail/support/byte.hpp>
#include <dacoexec/result.hpp>
#include <limits>

namespace dacoexec::detail::codec {
constexpr auto advance_count(std::uint64_t &total, std::uint64_t amount, field operation) noexcept -> result<void>
{
  if (amount > std::numeric_limits<std::uint64_t>::max() - total) {
    return result<void>::fail({ errc::numeric_overflow, operation });
  }
  total += amount;
  return result<void>::success();
}

constexpr auto advance_bytes_as_bits(std::uint64_t &bits, std::uint64_t bytes) noexcept -> result<void>
{
  if (bytes > std::numeric_limits<std::uint64_t>::max() / support::bits_per_byte) {
    return result<void>::fail({ errc::numeric_overflow, field::input });
  }
  return advance_count(bits, bytes * support::bits_per_byte, field::input);
}
}// namespace dacoexec::detail::codec
#endif
