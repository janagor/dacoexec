//! DSS1 frame-local token groups.
#ifndef DACOEXEC_LZSS_TOKENS_HPP
#define DACOEXEC_LZSS_TOKENS_HPP

#include <cstddef>
#include <cstdint>
#include <dacoexec/detail/lz77/history.hpp>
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

[[nodiscard]] inline auto take_byte(std::span<std::byte const> &input) -> std::byte
{
  if (input.empty()) { throw exception(errc::invalid_payload, "Short LZSS token group"); }
  auto const value = input.front();
  input = input.subspan(1);
  return value;
}

[[nodiscard]] inline auto decode_tokens(std::span<std::byte const> input, std::size_t size) -> std::vector<std::byte>
{
  std::vector<std::byte> output;
  output.reserve(size);
  lz77::bounded_history<window, longest> history;
  while (output.size() < size) {
    auto flags = take_byte(input);
    for (std::size_t bit = 0; bit < group_size && output.size() < size; ++bit) {
      if ((flags & std::byte{ 1 }) != std::byte{}) {
        auto const value = take_byte(input);
        output.push_back(value);
        history.push(value);
      } else {
        constexpr auto width = sizeof(std::uint16_t);
        if (input.size() < width) { throw exception(errc::invalid_payload, "Short LZSS match"); }
        std::size_t const packed = support::read_u16_le(input.first<width>());
        input = input.subspan(width);
        history.copy((packed & (window - 1)) + 1,
          (packed >> distance_bits) + lz77::min_length,
          size - output.size(),
          [&](std::byte value) -> void { output.push_back(value); });
      }
      flags >>= 1;
    }
    if (flags != std::byte{}) { throw exception(errc::invalid_payload, "Nonzero unused LZSS flags"); }
  }
  if (!input.empty()) { throw exception(errc::invalid_payload, "Extra LZSS bytes"); }
  return output;
}
}// namespace dacoexec::detail::lzss
#endif
