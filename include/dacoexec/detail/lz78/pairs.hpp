//! D781 phrase pairs and optional terminal prefix.
#ifndef DACOEXEC_LZ78_PAIRS_HPP
#define DACOEXEC_LZ78_PAIRS_HPP

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <dacoexec/detail/lz78/dictionary.hpp>
#include <dacoexec/detail/support/endian.hpp>
#include <dacoexec/error.hpp>
#include <span>
#include <vector>

namespace dacoexec::detail::lz78 {
inline constexpr auto index_width = sizeof(std::uint16_t);
inline constexpr auto pair_width = index_width + 1;

[[nodiscard]] inline auto encode_pairs(std::span<std::byte const> input) -> std::vector<std::byte>
{
  std::vector<std::byte> output;
  // Each emitted pair or final index consumes at least one source byte.
  if (input.size() > output.max_size() / pair_width) {
    throw exception(errc::numeric_overflow, "LZ78 candidate too large");
  }
  output.reserve(input.size() * pair_width);
  auto const write_index = [&](std::uint16_t index) -> void {
    for (auto value : support::write_u16_le(index)) { output.push_back(value); }
  };
  auto const tail = parse(input, [&](std::uint16_t parent, std::byte suffix) -> void {
    write_index(parent);
    output.push_back(suffix);
  });
  if (tail != 0) { write_index(tail); }
  return output;
}

}// namespace dacoexec::detail::lz78
#endif// DACOEXEC_LZ78_PAIRS_HPP
