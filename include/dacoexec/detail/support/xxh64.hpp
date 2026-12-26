//! Streaming XXH64 with seed zero. Zstandard stores the low 32 bits.
#ifndef DACOEXEC_DETAIL_SUPPORT_XXH64_HPP
#define DACOEXEC_DETAIL_SUPPORT_XXH64_HPP
#include <algorithm>
#include <array>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <dacoexec/detail/support/endian.hpp>
#include <span>

namespace dacoexec::detail::support {
class xxh64
{
  using word = std::uint64_t;
  using view = std::span<std::byte const>;
  static constexpr word prime1 = 0x9e3779b185ebca87ULL;
  static constexpr word prime2 = 0xc2b2ae3d27d4eb4fULL;
  static constexpr word prime3 = 0x165667b19e3779f9ULL;
  static constexpr word prime4 = 0x85ebca77c2b2ae63ULL;
  static constexpr word prime5 = 0x27d4eb2f165667c5ULL;
  static constexpr std::size_t stripe_size = 32;
  std::array<word, 4> lanes_{ 0x60ea27eeadc0b5d6ULL, prime2, 0, 0x61c8864e7a143579ULL };
  std::array<std::byte, stripe_size> pending_{};
  std::size_t buffered_{};
  word length_{};

  // NOLINTBEGIN(cppcoreguidelines-avoid-magic-numbers,readability-magic-numbers) XXH64 round and avalanche constants.
  static auto round(word lane, word value) noexcept -> word { return std::rotl(lane + (value * prime2), 31) * prime1; }

  void stripe(view bytes) noexcept
  {
    for (auto &lane : lanes_) {
      lane = round(lane, read_le<word>(bytes.first<sizeof(word)>()));
      bytes = bytes.subspan(sizeof(word));
    }
  }

public:
  void update(view bytes) noexcept
  {
    length_ += bytes.size();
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
    auto hash = prime5;
    if (length_ >= stripe_size) {
      hash = std::rotl(lanes_.at(0), 1) + std::rotl(lanes_.at(1), 7) + std::rotl(lanes_.at(2), 12)
             + std::rotl(lanes_.at(3), 18);
      for (auto lane : lanes_) {
        hash ^= round(0, lane);
        hash = (hash * prime1) + prime4;
      }
    }
    hash += length_;
    auto bytes = std::span(pending_).first(buffered_);
    while (bytes.size() >= sizeof(word)) {
      hash = (std::rotl(hash ^ round(0, read_le<word>(bytes.first<sizeof(word)>())), 27) * prime1) + prime4;
      bytes = bytes.subspan(sizeof(word));
    }
    if (bytes.size() >= 4) {
      hash = (std::rotl(hash ^ (read_u32_le(bytes.first<4>()) * prime1), 23) * prime2) + prime3;
      bytes = bytes.subspan(4);
    }
    for (auto byte : bytes) { hash = std::rotl(hash ^ (std::to_integer<word>(byte) * prime5), 11) * prime1; }
    hash = (hash ^ (hash >> 33U)) * prime2;
    hash = (hash ^ (hash >> 29U)) * prime3;
    return hash ^ (hash >> 32U);
  }

  // NOLINTEND(cppcoreguidelines-avoid-magic-numbers,readability-magic-numbers)
};
}// namespace dacoexec::detail::support
#endif
