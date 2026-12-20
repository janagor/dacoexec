//! Raw liblzf-compatible control stream without a file header.
#ifndef DACOEXEC_LZF_BLOCK_HPP
#define DACOEXEC_LZF_BLOCK_HPP
#include <cstddef>
#include <dacoexec/detail/lz77/history.hpp>
#include <dacoexec/detail/lz77/matcher.hpp>
#include <dacoexec/error.hpp>
#include <span>
#include <vector>

namespace dacoexec::detail::lzf {
inline constexpr std::size_t window = 8192;
inline constexpr std::size_t longest = 264;
inline constexpr unsigned low_bits = 8;
inline constexpr unsigned length_shift = 5;
inline constexpr std::size_t literal_limit = 1U << length_shift;
inline constexpr std::size_t extended = 7;

[[nodiscard]] inline auto encode(std::span<std::byte const> input) -> std::vector<std::byte>
{
  std::vector<std::byte> output;
  // A match saves at least one byte, paying for a possible extra literal run.
  auto const overhead = (input.size() / literal_limit) + static_cast<std::size_t>(input.size() % literal_limit != 0);
  if (input.size() > output.max_size() - overhead) { throw exception(errc::numeric_overflow, "LZF block too large"); }
  output.reserve(input.size() + overhead);
  std::size_t literals = 0;
  lz77::bounded_matcher<window, longest>(input, {}).parse([&](lz77::token const &next) -> void {
    if (next.distance_ == 0) {
      if (literals == 0) { output.emplace_back(); }
      output.at(output.size() - 1 - literals) = static_cast<std::byte>(literals);
      output.push_back(next.literal_);
      literals = (literals + 1) % literal_limit;
      return;
    }
    literals = 0;
    auto const offset = next.distance_ - 1;
    auto const length = next.length_ - 2;
    auto const field = length < extended ? length : extended;
    output.push_back(static_cast<std::byte>((field << length_shift) | (offset >> low_bits)));
    if (length >= extended) { output.push_back(static_cast<std::byte>(length - extended)); }
    output.push_back(static_cast<std::byte>(offset & ((1U << low_bits) - 1)));
  });
  return output;
}

[[nodiscard]] inline auto take(std::span<std::byte const> &input) -> std::size_t
{
  if (input.empty()) { throw exception(errc::truncated_input, "Short LZF match"); }
  auto const value = std::to_integer<std::size_t>(input.front());
  input = input.subspan(1);
  return value;
}

[[nodiscard]] inline auto decode(std::span<std::byte const> input, std::size_t expected) -> std::vector<std::byte>
{
  std::vector<std::byte> output;
  output.reserve(expected);
  lz77::bounded_history<window, longest> history;
  while (!input.empty()) {
    auto const control = take(input);
    auto const remaining = expected - output.size();
    if (control < literal_limit) {
      auto const count = control + 1;
      if (count > input.size()) { throw exception(errc::truncated_input, "Short LZF literals"); }
      if (count > remaining) { throw exception(errc::invalid_payload, "Excess LZF literals"); }
      for (auto value : input.first(count)) {
        output.push_back(value);
        history.push(value);
      }
      input = input.subspan(count);
    } else {
      auto length = control >> length_shift;
      if (length == extended) { length += take(input); }
      auto const distance = ((control & (literal_limit - 1)) << low_bits) + take(input) + 1;
      history.copy(distance, length + 2, remaining, [&](std::byte value) -> void { output.push_back(value); });
    }
  }
  if (output.size() != expected) { throw exception(errc::invalid_payload, "Wrong LZF output size"); }
  return output;
}
}// namespace dacoexec::detail::lzf
#endif
