//! Common RFC 1950 framing definitions.
#ifndef DACOEXEC_DETAIL_ZLIB_FORMAT_HPP
#define DACOEXEC_DETAIL_ZLIB_FORMAT_HPP
#include <array>
#include <cstddef>
#include <cstdint>
#include <span>

namespace dacoexec::detail::zlib {
class adler32
{
public:
  void update(std::span<std::byte const> bytes) noexcept
  {
    constexpr std::uint32_t modulus = 65521;
    for (auto value : bytes) {
      low_ = (low_ + std::to_integer<unsigned>(value)) % modulus;
      high_ = (high_ + low_) % modulus;
    }
  }

  [[nodiscard]] auto value() const noexcept -> std::uint32_t
  {
    constexpr unsigned half = 16;
    return (high_ << half) | low_;
  }

private:
  std::uint32_t low_ = 1;
  std::uint32_t high_ = 0;
};

inline constexpr std::array header{ std::byte{ 0x78 }, std::byte{ 0x9c } };
inline constexpr std::size_t trailer_size = 4;
inline constexpr auto overhead = header.size() + trailer_size;

}// namespace dacoexec::detail::zlib
#endif
