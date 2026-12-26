//! MSB-first fields bounded by an explicit count of valid bits.
#ifndef DACOEXEC_DETAIL_BIT_INPUT_HPP
#define DACOEXEC_DETAIL_BIT_INPUT_HPP
#include <cstddef>
#include <cstdint>
#include <dacoexec/detail/support/byte.hpp>
#include <dacoexec/result.hpp>
#include <limits>
#include <span>

namespace dacoexec::detail::bit {
class input
{
public:
  [[nodiscard]] constexpr auto reset(std::span<std::byte const> bytes, std::size_t valid_bits) noexcept -> result<void>
  {
    *this = {};
    auto const whole = valid_bits / support::bits_per_byte;
    if (whole > bytes.size() || (whole == bytes.size() && valid_bits % support::bits_per_byte != 0)) {
      return result<void>::fail({ errc::invalid_argument, field::limits });
    }
    bytes_ = bytes;
    end_ = valid_bits;
    ready_ = true;
    return result<void>::success();
  }

  [[nodiscard]] constexpr auto remaining_bits() const noexcept -> std::size_t { return end_ - position_; }

  [[nodiscard]] constexpr auto bit_offset() const noexcept -> std::size_t { return position_; }

  [[nodiscard]] constexpr auto read_bit() noexcept -> result<bool>
  {
    if (!ready_) { return result<bool>::fail({ errc::invalid_state, field::session }); }
    if (position_ == end_) { return result<bool>::fail({ errc::truncated_input, field::input, end_ }); }
    return result<bool>::success(next_bit());
  }

  [[nodiscard]] constexpr auto read_bits(unsigned width) noexcept -> result<std::uint64_t>
  {
    using value = result<std::uint64_t>;
    if (!ready_) { return value::fail({ errc::invalid_state, field::session }); }
    if (width > std::numeric_limits<std::uint64_t>::digits) {
      return value::fail({ errc::invalid_argument, field::limits });
    }
    if (width > remaining_bits()) { return value::fail({ errc::truncated_input, field::input, end_ }); }
    std::uint64_t bits = 0;
    for (unsigned i = 0; i < width; ++i) { bits = (bits << 1U) | static_cast<unsigned>(next_bit()); }
    return value::success(bits);
  }

private:
  constexpr auto next_bit() noexcept -> bool
  {
    auto const shift = support::bits_per_byte - 1U - static_cast<unsigned>(position_ % support::bits_per_byte);
    auto const byte = std::to_integer<unsigned>(bytes_.subspan(position_ / support::bits_per_byte).front());
    ++position_;
    return ((byte >> shift) & 1U) != 0;
  }

  std::span<std::byte const> bytes_;
  std::size_t end_ = 0;
  std::size_t position_ = 0;
  bool ready_ = false;
};
}// namespace dacoexec::detail::bit
#endif
