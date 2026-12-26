//! Snappy accepts redundant continuation groups within the five-byte u32 limit.
#ifndef DACOEXEC_DETAIL_SNAPPY_PREFIX_HPP
#define DACOEXEC_DETAIL_SNAPPY_PREFIX_HPP
#include <cstdint>
#include <dacoexec/result.hpp>
#include <limits>

namespace dacoexec::detail::snappy {
inline constexpr std::uint32_t group_mask = 127;
inline constexpr unsigned group_width = 7;

struct length_prefix
{
  std::uint32_t value_ = 0;
  unsigned shift_ = 0;
  bool complete_ = false;

  // NOLINTNEXTLINE(bugprone-easily-swappable-parameters) The wire byte and prefix start have different widths.
  auto append(std::uint32_t byte, std::uint64_t start) noexcept -> result<void>
  {
    if (byte > (std::numeric_limits<std::uint32_t>::max() >> shift_)) {
      return result<void>::fail({ errc::invalid_payload, field::plain_size, start });
    }
    value_ |= (byte & group_mask) << shift_;
    complete_ = byte <= group_mask;
    if (!complete_) { shift_ += group_width; }
    return result<void>::success();
  }
};
}// namespace dacoexec::detail::snappy
#endif
