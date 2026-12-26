//! BZh units, first-stage CRC and dense byte alphabet.
#ifndef DACOEXEC_DETAIL_BZIP2_COMMON_HPP
#define DACOEXEC_DETAIL_BZIP2_COMMON_HPP
#include <array>
#include <bit>
#include <bitset>
#include <cstddef>
#include <cstdint>
#include <dacoexec/detail/support/byte.hpp>
#include <limits>

namespace dacoexec::detail::bzip2 {
inline constexpr std::size_t level_unit = 100000;
inline constexpr std::size_t max_level = 9;
inline constexpr std::size_t byte_values = 256;
inline constexpr std::size_t run_prefix = 4;
inline constexpr std::size_t max_run = byte_values - 1;

inline constexpr unsigned top_byte_shift = 24;
inline constexpr auto crc_table = []() -> std::array<std::uint32_t, byte_values> {
  constexpr std::uint32_t polynomial = 0x04c11db7;
  constexpr std::uint32_t high_bit = 0x80000000;
  std::array<std::uint32_t, byte_values> table{};
  for (std::size_t i = 0; i < table.size(); ++i) {
    auto value = static_cast<std::uint32_t>(i) << top_byte_shift;
    for (unsigned bit = 0; bit < support::bits_per_byte; ++bit) {
      value = (value << 1U) ^ ((value & high_bit) == 0 ? 0 : polynomial);
    }
    table.at(i) = value;
  }
  return table;
}();

class block_crc
{
public:
  void append(std::byte value, std::size_t count) noexcept
  {
    for (std::size_t i = 0; i < count; ++i) {
      auto const index = (state_ >> top_byte_shift) ^ std::to_integer<unsigned>(value);
      state_ = (state_ << support::bits_per_byte) ^ crc_table.at(index);
    }
  }

  [[nodiscard]] auto value() const noexcept -> std::uint32_t { return ~state_; }

private:
  std::uint32_t state_ = std::numeric_limits<std::uint32_t>::max();
};

[[nodiscard]] constexpr auto combine(std::uint32_t previous, std::uint32_t checksum) noexcept -> std::uint32_t
{ return std::rotl(previous, 1) ^ checksum; }

using byte_map = std::bitset<byte_values>;
inline constexpr auto max_symbols = byte_values + 2;
inline constexpr unsigned run_a = 0;
inline constexpr unsigned run_b = 1;

// Use the ordinary byte MTF list on dense indices. All unused indices
// stay at the back and never affect a rank.
struct alphabet
{
  alphabet() = default;

  explicit alphabet(byte_map const &used) noexcept
  {
    for (std::size_t i = 0; i < used.size(); ++i) {
      if (used.test(i)) {
        index_.at(i) = static_cast<std::byte>(size_);
        bytes_.at(size_++) = static_cast<std::byte>(i);
      }
    }
  }

  [[nodiscard]] auto eob() const noexcept -> unsigned { return size_ + 1; }

  std::array<std::byte, byte_values> index_{};
  std::array<std::byte, byte_values> bytes_{};
  unsigned size_ = 0;
};

}// namespace dacoexec::detail::bzip2
#endif
