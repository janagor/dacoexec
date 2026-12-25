#ifndef DACOEXEC_CODEC_FRAME_CHECK_HPP
#define DACOEXEC_CODEC_FRAME_CHECK_HPP
#include <cstddef>
#include <cstdint>
#include <dacoexec/detail/support/crc32.hpp>
#include <dacoexec/result.hpp>
#include <optional>
#include <span>

namespace dacoexec::detail::codec {
struct frame_check
{
  std::uint32_t checksum_ = 0;

  void extend(std::span<std::byte const> bytes) noexcept { checksum_ = support::extend_crc32(checksum_, bytes); }

  [[nodiscard]] auto verify(std::uint32_t expected, std::optional<std::uint64_t> position = std::nullopt) const noexcept
    -> result<void>
  {
    if (checksum_ != expected) { return result<void>::fail({ errc::checksum_mismatch, field::checksum, position }); }
    return result<void>::success();
  }
};
}// namespace dacoexec::detail::codec
#endif
