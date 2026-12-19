//! D771 token groups, independent of the enclosing archive.
#ifndef DACOEXEC_LZ77_TOKENS_HPP
#define DACOEXEC_LZ77_TOKENS_HPP

#include <cstddef>
#include <cstdint>
#include <dacoexec/detail/lz77/history.hpp>
#include <dacoexec/detail/lz77/matcher.hpp>
#include <dacoexec/detail/support/endian.hpp>
#include <dacoexec/error.hpp>
#include <span>
#include <vector>

namespace dacoexec::detail::lz77 {
inline constexpr std::size_t group_size = 8;

[[nodiscard]] inline auto encode_tokens(std::span<std::byte const> input) -> std::vector<std::byte>
{
  std::vector<std::byte> output;
  // A three-byte match consumes at least three input bytes.
  auto const flags = (input.size() / group_size) + static_cast<std::size_t>(input.size() % group_size != 0);
  if (input.size() > output.max_size() - flags) { throw exception(errc::numeric_overflow, "LZ77 candidate too large"); }
  output.reserve(input.size() + flags);

  std::size_t flag_position = 0;
  std::size_t bit = 0;
  matcher(input, {}).parse([&](token const &next) -> void {
    if (bit == 0) {
      flag_position = output.size();
      output.push_back(std::byte{});
    }
    if (next.distance_ == 0) {
      output.push_back(next.literal_);
    } else {
      output.at(flag_position) |= std::byte{ 1 } << bit;
      // The matcher caps distance at 32768 and length minus three at 255.
      for (auto value : support::write_u16_le(static_cast<std::uint16_t>(next.distance_))) { output.push_back(value); }
      output.push_back(static_cast<std::byte>(next.length_ - min_length));
    }
    bit = (bit + 1) % group_size;
  });
  return output;
}

[[nodiscard]] inline auto take_byte(std::span<std::byte const> &input) -> std::byte
{
  if (input.empty()) { throw exception(errc::invalid_payload, "Short LZ77 token group"); }
  auto const value = input.front();
  input = input.subspan(1);
  return value;
}

[[nodiscard]] inline auto decode_tokens(std::span<std::byte const> input, std::size_t size) -> std::vector<std::byte>
{
  std::vector<std::byte> output;
  output.reserve(size);
  history window;
  while (output.size() < size) {
    auto flags = take_byte(input);
    for (std::size_t bit = 0; bit < group_size && output.size() < size; ++bit) {
      if ((flags & std::byte{ 1 }) == std::byte{}) {
        auto const value = take_byte(input);
        output.push_back(value);
        window.push(value);
      } else {
        constexpr auto width = sizeof(std::uint16_t);
        if (input.size() < width + 1) { throw exception(errc::invalid_payload, "Short LZ77 match"); }
        auto const distance = support::read_u16_le(input.first<width>());
        input = input.subspan(width);
        auto const length = min_length + std::to_integer<std::size_t>(take_byte(input));
        window.copy(distance, length, size - output.size(), [&](std::byte value) -> void { output.push_back(value); });
      }
      flags >>= 1;
    }
    if (flags != std::byte{}) { throw exception(errc::invalid_payload, "Nonzero unused LZ77 flags"); }
  }
  if (!input.empty()) { throw exception(errc::invalid_payload, "Extra LZ77 payload bytes"); }
  return output;
}
}// namespace dacoexec::detail::lz77

#endif// DACOEXEC_LZ77_TOKENS_HPP
