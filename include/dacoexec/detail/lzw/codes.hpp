//! DLW1 fixed-width MSB-first code streams.
#ifndef DACOEXEC_LZW_CODES_HPP
#define DACOEXEC_LZW_CODES_HPP

#include <cstddef>
#include <cstdint>
#include <dacoexec/bit.hpp>
#include <dacoexec/detail/lzw/dictionary.hpp>
#include <dacoexec/detail/support/byte.hpp>
#include <dacoexec/error.hpp>
#include <iterator>
#include <limits>
#include <span>
#include <vector>

namespace dacoexec::detail::lzw {
[[nodiscard]] inline auto encode_codes(std::span<std::byte const> input) -> std::vector<std::byte>
{
  std::vector<std::byte> output;
  // At most one code per input byte, so reserve ceil(3 * N / 2).
  auto const extra = (input.size() / 2) + (input.size() % 2);
  if (input.size() > output.max_size() || extra > output.max_size() - input.size()) {
    throw exception(errc::numeric_overflow, "LZW candidate too large");
  }
  output.reserve(input.size() + extra);
  bit_writer writer(std::back_inserter(output));
  parse(input, [&](std::uint16_t code) -> void { writer.write_bits({ .value_ = code, .bit_count_ = code_width }); });
  static_cast<void>(writer.finish());
  return output;
}

}// namespace dacoexec::detail::lzw
#endif// DACOEXEC_LZW_CODES_HPP
