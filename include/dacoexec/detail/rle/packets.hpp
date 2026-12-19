//! Greedy literal and repeat packets, independent of archive framing and RAW fallback.
#ifndef DACOEXEC_RLE_PACKETS_HPP
#define DACOEXEC_RLE_PACKETS_HPP

#include <cstddef>
#include <dacoexec/error.hpp>
#include <span>
#include <vector>

namespace dacoexec::detail::rle {
inline constexpr std::size_t max_literals = 128;
inline constexpr std::size_t min_run = 3;
inline constexpr std::size_t max_run = 130;
inline constexpr std::size_t run_bias = max_literals - min_run;

[[nodiscard]] inline auto starts_run(std::span<std::byte const> input) noexcept -> bool
{
  return input.size() >= min_run && input.front() == input.subspan(1).front()
         && input.front() == input.subspan(2).front();
}

[[nodiscard]] inline auto encode_prefixed_packets(std::span<std::byte const> input, std::span<std::byte const> prefix)
  -> std::vector<std::byte>
{
  std::vector<std::byte> output;
  // Each repeat saves at least one byte, paying for a preceding short literal packet.
  auto const overhead = (input.size() / max_literals) + static_cast<std::size_t>(input.size() % max_literals != 0);
  if (input.size() > output.max_size() - overhead || prefix.size() > output.max_size() - overhead - input.size()) {
    throw exception(errc::numeric_overflow, "RLE packet buffer too large");
  }
  output.reserve(prefix.size() + input.size() + overhead);
  output.insert(output.end(), prefix.begin(), prefix.end());
  while (!input.empty()) {
    if (starts_run(input)) {
      auto length = min_run;
      while (length < max_run && length < input.size() && input.subspan(length).front() == input.front()) { ++length; }
      output.push_back(static_cast<std::byte>(length + run_bias));
      output.push_back(input.front());
      input = input.subspan(length);
    } else {
      std::size_t length = 1;
      while (length < max_literals && length < input.size() && !starts_run(input.subspan(length))) { ++length; }
      output.push_back(static_cast<std::byte>(length - 1));
      auto const literals = input.first(length);
      output.insert(output.end(), literals.begin(), literals.end());
      input = input.subspan(length);
    }
  }
  return output;
}

[[nodiscard]] inline auto encode_packets(std::span<std::byte const> input) -> std::vector<std::byte>
{ return encode_prefixed_packets(input, {}); }

// The caller limits the declared size before decoding. No packet may expand past it.
[[nodiscard]] inline auto decode_packets(std::span<std::byte const> input, std::size_t size) -> std::vector<std::byte>
{
  std::vector<std::byte> output;
  output.reserve(size);
  while (!input.empty()) {
    auto const control = std::to_integer<std::size_t>(input.front());
    input = input.subspan(1);
    auto const repeat = control >= max_literals;
    auto const length = repeat ? control - run_bias : control + 1;
    auto const consumed = repeat ? 1U : length;
    if (consumed > input.size() || length > size - output.size()) {
      throw exception(errc::invalid_payload, "Invalid RLE packet length");
    }
    if (repeat) {
      output.insert(output.end(), length, input.front());
    } else {
      auto const literals = input.first(length);
      output.insert(output.end(), literals.begin(), literals.end());
    }
    input = input.subspan(consumed);
  }
  if (output.size() != size) { throw exception(errc::invalid_payload, "Short RLE output"); }
  return output;
}
}// namespace dacoexec::detail::rle

#endif// DACOEXEC_RLE_PACKETS_HPP
