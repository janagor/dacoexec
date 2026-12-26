//! Incremental XXH32 with seed zero for LZ4 frames.
#ifndef DACOEXEC_DETAIL_LZ4_XXH32_HPP
#define DACOEXEC_DETAIL_LZ4_XXH32_HPP
#include <algorithm>
#include <array>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <dacoexec/detail/support/endian.hpp>
#include <span>

namespace dacoexec::detail::lz4 {
class xxh32
{
  using word = std::uint32_t;
  static constexpr word prime1 = 0x9e3779b1U;
  static constexpr word prime2 = 0x85ebca77U;
  static constexpr word prime3 = 0xc2b2ae3dU;
  static constexpr word prime4 = 0x27d4eb2fU;
  static constexpr word prime5 = 0x165667b1U;
  static constexpr std::size_t stripe_size = 16;
  // Narrow the initial lane constants explicitly for checked builds.
  static constexpr auto modulus = std::uint64_t{ 1 } << 32U;
  std::array<word, 4> lanes_{ static_cast<word>(std::uint64_t{ prime1 } + prime2),
    prime2,
    0U,
    static_cast<word>(modulus - prime1) };
  std::array<std::byte, stripe_size> pending_{};
  std::size_t buffered_ = 0;
  word length_ = 0;
  bool striped_ = false;

  // NOLINTBEGIN(cppcoreguidelines-avoid-magic-numbers,readability-magic-numbers) XXH32 rotation and avalanche
  // constants.
  void stripe(std::span<std::byte const> bytes) noexcept
  {
    striped_ = true;
    for (auto &lane : lanes_) {
      lane = std::rotl(lane + (support::read_u32_le(bytes.first<sizeof(word)>()) * prime2), 13) * prime1;
      bytes = bytes.subspan(sizeof(word));
    }
  }

public:
  void update(std::span<std::byte const> bytes) noexcept
  {
    // The finalizer adds only the low 32 bits. Track the long-input path separately.
    length_ += static_cast<word>(bytes.size());
    if (buffered_ != 0) {
      auto const count = std::min(bytes.size(), stripe_size - buffered_);
      std::ranges::copy(bytes.first(count), std::span(pending_).subspan(buffered_).begin());
      buffered_ += count;
      if (buffered_ < stripe_size) { return; }
      stripe(pending_);
      bytes = bytes.subspan(count);
    }
    while (bytes.size() >= stripe_size) {
      stripe(bytes.first(stripe_size));
      bytes = bytes.subspan(stripe_size);
    }
    buffered_ = bytes.size();
    std::ranges::copy(bytes, pending_.begin());
  }

  [[nodiscard]] auto digest() const noexcept -> word
  {
    auto result = striped_ ? std::rotl(lanes_.at(0), 1) + std::rotl(lanes_.at(1), 7) + std::rotl(lanes_.at(2), 12)
                               + std::rotl(lanes_.at(3), 18)
                           : prime5;
    result += length_;
    auto bytes = std::span(pending_).first(buffered_);
    while (bytes.size() >= sizeof(word)) {
      result = std::rotl(result + (support::read_u32_le(bytes.first<sizeof(word)>()) * prime3), 17) * prime4;
      bytes = bytes.subspan(sizeof(word));
    }
    for (auto byte : bytes) { result = std::rotl(result + (std::to_integer<word>(byte) * prime5), 11) * prime1; }
    result = (result ^ (result >> 15U)) * prime2;
    result = (result ^ (result >> 13U)) * prime3;
    return result ^ (result >> 16U);
  }

  // NOLINTEND(cppcoreguidelines-avoid-magic-numbers,readability-magic-numbers)
};

[[nodiscard]] inline auto checksum(std::span<std::byte const> bytes) noexcept -> std::uint32_t
{
  xxh32 hash;
  hash.update(bytes);
  return hash.digest();
}
}// namespace dacoexec::detail::lz4
#endif
