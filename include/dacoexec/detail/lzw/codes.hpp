//! DLW1 fixed-width MSB-first code streams.
#ifndef DACOEXEC_LZW_CODES_HPP
#define DACOEXEC_LZW_CODES_HPP

#include <cstddef>
#include <cstdint>
#include <dacoexec/bit.hpp>
#include <dacoexec/detail/lz/phrase.hpp>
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

[[nodiscard]] inline auto decode_codes(std::span<std::byte const> input, std::size_t size) -> std::vector<std::byte>
{
  if (input.size() > std::numeric_limits<std::size_t>::max() / support::bits_per_byte) {
    throw exception(errc::numeric_overflow, "LZW bit count overflow");
  }
  bit_reader reader(input, input.size() * support::bits_per_byte);
  std::vector<std::byte> output;
  output.reserve(size);
  std::vector<lz::phrase> phrases;
  phrases.reserve(code_count);
  for (std::size_t literal = 0; literal < literal_count; ++literal) {
    phrases.push_back({ .length_ = 1, .suffix_ = static_cast<std::byte>(literal) });
  }

  std::uint16_t previous = 0;
  while (output.size() < size) {
    if (reader.remaining_bits() < code_width) { throw exception(errc::invalid_payload, "Short LZW code"); }
    auto const code = static_cast<std::uint16_t>(reader.read_bits(code_width));
    bool const forward = code == phrases.size();
    if (code > phrases.size() || (forward && output.empty())) {
      throw exception(errc::invalid_payload, "Unknown LZW code");
    }

    // Only the entry about to be inserted can refer to itself. It spells
    // the previous phrase followed by that phrase's own first byte.
    auto const index = forward ? previous : code;
    auto const length = static_cast<std::size_t>(phrases.at(index).length_) + static_cast<std::size_t>(forward);
    auto const begin = output.size();
    if (length > size - begin) { throw exception(errc::invalid_payload, "LZW phrase exceeds frame"); }
    lz::append_phrase(phrases, index, output);
    auto const first = output.at(begin);
    if (forward) { output.push_back(first); }

    if (begin != 0 && phrases.size() < code_count) {
      // The longest possible phrase has 1 + (4096 - 256) bytes.
      auto const next_length = static_cast<std::uint16_t>(phrases.at(previous).length_ + 1);
      phrases.push_back({ .parent_ = previous, .length_ = next_length, .suffix_ = first });
    }
    previous = code;
  }
  // With 12-bit codes an odd count leaves exactly one low zero nibble.
  constexpr auto padding = code_width - support::bits_per_byte;
  if (reader.remaining_bits() != 0 && (reader.remaining_bits() != padding || reader.read_bits(padding) != 0)) {
    throw exception(errc::invalid_payload, "Invalid LZW padding or trailing data");
  }
  return output;
}
}// namespace dacoexec::detail::lzw
#endif// DACOEXEC_LZW_CODES_HPP
