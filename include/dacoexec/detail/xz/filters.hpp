//! Reversible, block-local executable and byte-delta filters.
#ifndef DACOEXEC_DETAIL_XZ_FILTERS_HPP
#define DACOEXEC_DETAIL_XZ_FILTERS_HPP
#include <dacoexec/detail/support/big_endian.hpp>
#include <dacoexec/detail/support/endian.hpp>
#include <limits>

namespace dacoexec::xz {
enum class bcj : std::uint8_t { none = 0, powerpc = 5, arm = 7 };

struct filters
{
  bcj branch_ = bcj::none;
  std::uint32_t start_offset_{};
  unsigned delta_distance_{};
};
}// namespace dacoexec::xz

namespace dacoexec::detail::xz {
using dacoexec::xz::bcj;
using dacoexec::xz::filters;
inline constexpr unsigned word = 4;
inline constexpr unsigned maximum_delta = 1U << support::bits_per_byte;

constexpr auto valid(filters chain) noexcept -> bool
{
  auto const branch = chain.branch_;
  return (branch == bcj::none ? chain.start_offset_ == 0 : (branch == bcj::arm || branch == bcj::powerpc))
         && chain.start_offset_ % word == 0 && chain.delta_distance_ <= maximum_delta;
}

struct pipeline
{
  filters chain_{};
  std::array<std::uint8_t, maximum_delta> history_{};
  unsigned slot_{};

  void delta(std::span<std::byte> data, bool reverse) noexcept
  {
    if (chain_.delta_distance_ == 0) { return; }
    for (auto &value : data) {
      auto &past = history_.at(slot_);
      auto const original = std::to_integer<unsigned>(value);
      auto const plain = reverse ? original + past : original;
      value = static_cast<std::byte>(reverse ? plain : original - past);
      past = static_cast<std::uint8_t>(plain);
      if (++slot_ == chain_.delta_distance_) { slot_ = 0; }
    }
  }

  // Transform complete words only. Preserve an incomplete final word.
  void branch(std::span<std::byte> data, bool reverse) noexcept
  {
    if (chain_.branch_ == bcj::none) { return; }
    constexpr std::uint32_t arm_target = 0x00ffffff;
    constexpr std::uint32_t arm_call = 0xeb000000;
    constexpr std::uint32_t arm_bias = 8;
    constexpr std::uint32_t ppc_target = 0x03fffffc;
    constexpr std::uint32_t ppc_call = 0x48000001;
    while (data.size() >= word) {
      auto const encoded = data.first<word>();
      auto const position = chain_.start_offset_;
      if (chain_.branch_ == bcj::arm) {
        auto const instruction = support::read_u32_le(encoded);
        if ((instruction & ~arm_target) == arm_call) {
          auto const offset = (position + arm_bias) / word;
          auto const address = reverse ? instruction - offset : instruction + offset;
          std::ranges::copy(support::write_u32_le(arm_call | (address & arm_target)), encoded.begin());
        }
      } else {
        auto const instruction = support::read_be<std::uint32_t>(encoded);
        if ((instruction & ~ppc_target) == ppc_call) {
          auto const address = reverse ? instruction - position : instruction + position;
          std::ranges::copy(support::write_be(ppc_call | (address & ppc_target)), encoded.begin());
        }
      }
      chain_.start_offset_ += word;
      data = data.subspan(word);
    }
  }
};
}// namespace dacoexec::detail::xz
#endif
