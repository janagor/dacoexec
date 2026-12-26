//! RFC 1321 checksum of packed PCM for FLAC STREAMINFO.
#ifndef DACOEXEC_DETAIL_FLAC_MD5_HPP
#define DACOEXEC_DETAIL_FLAC_MD5_HPP
#include <algorithm>
#include <array>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <dacoexec/detail/support/endian.hpp>
#include <span>

namespace dacoexec::detail::flac {
// NOLINTBEGIN(cppcoreguidelines-avoid-magic-numbers,readability-magic-numbers) RFC 1321 constants, rotations and
// padding.
class md5
{
  std::array<std::uint32_t, 4> state_{ 0x67452301U, 0xefcdab89U, 0x98badcfeU, 0x10325476U };
  std::array<std::byte, 64> page_{};
  std::size_t filled_{};
  std::uint64_t count_{};
  static constexpr std::array<int, 16> shifts{ 7, 12, 17, 22, 5, 9, 14, 20, 4, 11, 16, 23, 6, 10, 15, 21 };
  static constexpr std::array<std::uint32_t, 64> constants{ 0xd76aa478U,
    0xe8c7b756U,
    0x242070dbU,
    0xc1bdceeeU,
    0xf57c0fafU,
    0x4787c62aU,
    0xa8304613U,
    0xfd469501U,
    0x698098d8U,
    0x8b44f7afU,
    0xffff5bb1U,
    0x895cd7beU,
    0x6b901122U,
    0xfd987193U,
    0xa679438eU,
    0x49b40821U,
    0xf61e2562U,
    0xc040b340U,
    0x265e5a51U,
    0xe9b6c7aaU,
    0xd62f105dU,
    0x2441453U,
    0xd8a1e681U,
    0xe7d3fbc8U,
    0x21e1cde6U,
    0xc33707d6U,
    0xf4d50d87U,
    0x455a14edU,
    0xa9e3e905U,
    0xfcefa3f8U,
    0x676f02d9U,
    0x8d2a4c8aU,
    0xfffa3942U,
    0x8771f681U,
    0x6d9d6122U,
    0xfde5380cU,
    0xa4beea44U,
    0x4bdecfa9U,
    0xf6bb4b60U,
    0xbebfbc70U,
    0x289b7ec6U,
    0xeaa127faU,
    0xd4ef3085U,
    0x4881d05U,
    0xd9d4d039U,
    0xe6db99e5U,
    0x1fa27cf8U,
    0xc4ac5665U,
    0xf4292244U,
    0x432aff97U,
    0xab9423a7U,
    0xfc93a039U,
    0x655b59c3U,
    0x8f0ccc92U,
    0xffeff47dU,
    0x85845dd1U,
    0x6fa87e4fU,
    0xfe2ce6e0U,
    0xa3014314U,
    0x4e0811a1U,
    0xf7537e82U,
    0xbd3af235U,
    0x2ad7d2bbU,
    0xeb86d391U };

  void transform() noexcept
  {
    std::array<std::uint32_t, 16> words{};
    auto pending = std::span<std::byte const>(page_);
    for (auto &value : words) {
      value = support::read_u32_le(pending.first<4>());
      pending = pending.subspan(4);
    }
    auto [first, second, third, fourth] = state_;
    for (unsigned i = 0; i < 64; ++i) {
      unsigned index{};
      std::uint32_t mix{};
      switch (i / 16) {
      case 0:
        mix = (second & third) | (~second & fourth);
        index = i;
        break;
      case 1:
        mix = (second & fourth) | (third & ~fourth);
        index = ((5 * i) + 1) % 16;
        break;
      case 2:
        mix = second ^ third ^ fourth;
        index = ((3 * i) + 5) % 16;
        break;
      default:
        mix = third ^ (second | ~fourth);
        index = (7 * i) % 16;
        break;
      }
      auto const sum = first + mix + constants.at(i) + words.at(index);
      auto const rotated = std::rotl(sum, shifts.at(((i / 16) * 4) + (i % 4)));
      first = fourth;
      fourth = third;
      third = second;
      second += rotated;
    }
    state_.at(0) += first;
    state_.at(1) += second;
    state_.at(2) += third;
    state_.at(3) += fourth;
    filled_ = 0;
  }

public:
  void update(std::span<std::byte const> data) noexcept
  {
    count_ += data.size();
    while (!data.empty()) {
      auto const chunk = data.first(std::min(page_.size() - filled_, data.size()));
      std::ranges::copy(chunk, std::span(page_).subspan(filled_).begin());
      data = data.subspan(chunk.size());
      filled_ += chunk.size();
      if (filled_ == page_.size()) { transform(); }
    }
  }

  [[nodiscard]] auto finish() noexcept -> std::array<std::byte, 16>
  {
    std::array<std::byte, 64> padding{ std::byte{ 0x80 } };
    auto const length = support::write_le(count_ * 8);
    update(std::span(padding).first(filled_ < 56 ? 56 - filled_ : 120 - filled_));
    update(length);
    std::array<std::byte, 16> output{};
    auto rest = std::span<std::byte>(output);
    for (auto value : state_) {
      std::ranges::copy(support::write_u32_le(value), rest.begin());
      rest = rest.subspan(4);
    }
    return output;
  }
};

// NOLINTEND(cppcoreguidelines-avoid-magic-numbers,readability-magic-numbers)
}// namespace dacoexec::detail::flac
#endif
