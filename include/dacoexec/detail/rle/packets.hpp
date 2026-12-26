//! Greedy literal and repeat packets, independent of archive framing and RAW fallback.
#ifndef DACOEXEC_RLE_PACKETS_HPP
#define DACOEXEC_RLE_PACKETS_HPP

#include <cstddef>
#include <dacoexec/detail/rle/packet_reader.hpp>
#include <dacoexec/result.hpp>
#include <span>
#include <vector>

namespace dacoexec::detail::rle {
[[nodiscard]] inline auto starts_run(std::span<std::byte const> input) noexcept -> bool
{
  return input.size() >= min_run && input.front() == input.subspan(1).front()
         && input.front() == input.subspan(2).front();
}

[[nodiscard]] inline auto build_packets(std::span<std::byte const> input,
  std::span<std::byte const> prefix,
  std::vector<std::byte> &output) -> result<void>
{
  output.clear();
  // Each repeat saves at least one byte, paying for a preceding short literal packet.
  auto const overhead = (input.size() / max_literals) + static_cast<std::size_t>(input.size() % max_literals != 0);
  if (input.size() > output.max_size() - overhead || prefix.size() > output.max_size() - overhead - input.size()) {
    return result<void>::fail({ errc::numeric_overflow, field::payload_size });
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
  return result<void>::success();
}

}// namespace dacoexec::detail::rle

#endif// DACOEXEC_RLE_PACKETS_HPP
