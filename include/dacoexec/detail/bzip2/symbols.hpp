//! Map between BWT last columns and bzip2's RUNA/RUNB, MTF and EOB alphabet.
#ifndef DACOEXEC_DETAIL_BZIP2_SYMBOLS_HPP
#define DACOEXEC_DETAIL_BZIP2_SYMBOLS_HPP

#include <array>
#include <bitset>
#include <cstddef>
#include <cstdint>
#include <dacoexec/detail/bzip2/block.hpp>
#include <dacoexec/detail/mtf/list.hpp>
#include <dacoexec/error.hpp>
#include <span>
#include <vector>

namespace dacoexec::detail::bzip2 {
using byte_map = std::bitset<byte_values>;
inline constexpr auto max_symbols = byte_values + 2;
inline constexpr unsigned run_a = 0;
inline constexpr unsigned run_b = 1;

// Use the ordinary byte MTF list on dense indices. All unused indices
// stay at the back and never affect a rank.
struct alphabet
{
  explicit alphabet(byte_map const &used)
  {
    for (std::size_t i = 0; i < used.size(); ++i) {
      if (used.test(i)) {
        index_.at(i) = static_cast<std::byte>(size_);
        bytes_.at(size_++) = static_cast<std::byte>(i);
      }
    }
    if (size_ == 0) { throw exception(errc::invalid_payload, "Empty bzip2 alphabet"); }
  }

  [[nodiscard]] auto eob() const noexcept -> unsigned { return size_ + 1; }

  std::array<std::byte, byte_values> index_{};
  std::array<std::byte, byte_values> bytes_{};
  unsigned size_ = 0;
};

using symbols = std::vector<std::uint16_t>;

[[nodiscard]] inline auto encode_symbols(std::span<std::byte const> last, alphabet const &map) -> symbols
{
  mtf::list ranks;
  symbols result;
  result.reserve(last.size() + 1);
  std::size_t zeros = 0;
  auto const flush = [&]() -> void {
    while (zeros != 0) {
      --zeros;
      result.push_back(static_cast<std::uint16_t>(zeros % 2));
      zeros /= 2;
    }
  };
  for (auto value : last) {
    auto const rank = ranks.encode(map.index_.at(std::to_integer<unsigned>(value)));
    if (rank == std::byte{}) {
      ++zeros;
    } else {
      flush();
      result.push_back(static_cast<std::uint16_t>(std::to_integer<unsigned>(rank) + 1));
    }
  }
  flush();
  result.push_back(static_cast<std::uint16_t>(map.eob()));
  return result;
}

template<class Next>
[[nodiscard]] auto decode_symbols(Next next, alphabet const &map, std::size_t limit) -> std::vector<std::byte>
{
  mtf::list ranks;
  std::vector<std::byte> result;
  result.reserve(limit);
  std::size_t unit = 1;
  for (auto symbol = next(); symbol != map.eob(); symbol = next()) {
    if (symbol <= run_b) {
      auto const digits = symbol == run_a ? 1U : 2U;
      if (unit > (limit - result.size()) / digits) {
        throw exception(errc::invalid_payload, "Excessive bzip2 zero run");
      }
      auto const front = std::to_integer<unsigned>(ranks.symbols().front());
      result.insert(result.end(), unit * digits, map.bytes_.at(front));
      unit *= 2;// at most twice the 900000-byte limit
    } else {
      if (symbol > map.eob() || result.size() == limit) {
        throw exception(errc::invalid_payload, "Invalid bzip2 rank or block size");
      }
      auto const index = ranks.decode(static_cast<std::byte>(symbol - 1));
      result.push_back(map.bytes_.at(std::to_integer<unsigned>(index)));
      unit = 1;
    }
  }
  return result;
}
}// namespace dacoexec::detail::bzip2
#endif
