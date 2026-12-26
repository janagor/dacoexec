//! DSS1 frame-local token groups.
#ifndef DACOEXEC_LZSS_TOKENS_HPP
#define DACOEXEC_LZSS_TOKENS_HPP

#include <cstddef>
#include <cstdint>
#include <dacoexec/detail/lz77/matcher.hpp>
#include <dacoexec/detail/support/endian.hpp>
#include <dacoexec/error.hpp>
#include <span>
#include <vector>

namespace dacoexec::detail::lzss {
inline constexpr std::size_t group_size = 8;
inline constexpr unsigned distance_bits = 12;
inline constexpr std::size_t window = 1U << distance_bits;
inline constexpr std::size_t longest = 18;

[[nodiscard]] inline auto encode_tokens(std::span<std::byte const> input) -> std::vector<std::byte>
{
  std::vector<std::byte> output;
  auto const groups = (input.size() / group_size) + static_cast<std::size_t>(input.size() % group_size != 0);
  if (input.size() > output.max_size() - groups) {
    throw exception(errc::numeric_overflow, "LZSS candidate too large");
  }
  output.reserve(input.size() + groups);
  std::size_t flags = 0;
  std::size_t bit = 0;
  lz77::bounded_matcher<window, longest>(input, {}).parse([&](lz77::token const &next) -> void {
    if (bit == 0) {
      flags = output.size();
      output.emplace_back();
    }
    if (next.distance_ == 0) {
      output.at(flags) |= std::byte{ 1 } << bit;
      output.push_back(next.literal_);
    } else {
      auto const packed = ((next.length_ - lz77::min_length) << distance_bits) | (next.distance_ - 1);
      for (auto value : support::write_u16_le(static_cast<std::uint16_t>(packed))) { output.push_back(value); }
    }
    bit = (bit + 1) % group_size;
  });
  return output;
}

}// namespace dacoexec::detail::lzss
#endif
