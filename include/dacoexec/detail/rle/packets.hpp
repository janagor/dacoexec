//! Greedy literal and repeat packets, independent of archive framing and RAW fallback.
#ifndef DACOEXEC_RLE_PACKETS_HPP
#define DACOEXEC_RLE_PACKETS_HPP

#include <cstddef>
#include <dacoexec/detail/rle/packet_reader.hpp>
#include <dacoexec/error.hpp>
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

// The unconverted BWT-RLE archive still exposes its throwing interface.
[[nodiscard]] inline auto encode_prefixed_packets(std::span<std::byte const> input, std::span<std::byte const> prefix)
  -> std::vector<std::byte>
{
  std::vector<std::byte> output;
  auto const encoded = build_packets(input, prefix, output);
  if (auto const *error = encoded.error_if()) { throw exception(error->code_, "RLE packet buffer too large"); }
  return output;
}

[[nodiscard]] inline auto encode_packets(std::span<std::byte const> input) -> std::vector<std::byte>
{ return encode_prefixed_packets(input, {}); }

// The caller limits the declared size before decoding. No packet may expand past it.
[[nodiscard]] inline auto decode_packets(std::span<std::byte const> input, std::size_t size) -> std::vector<std::byte>
{
  std::vector<std::byte> output(size);
  auto remaining = std::span(output);
  packet_reader packet;
  while (!input.empty()) {
    auto const status = packet.start(input.front(), input.size() - 1, remaining.size());
    if (auto const *error = status.error_if()) { throw exception(error->code_, "Invalid RLE packet length"); }
    input = input.subspan(1);
    auto const consumed = packet.required(input.size());
    remaining = remaining.subspan(packet.expand(input.first(consumed), remaining));
    input = input.subspan(consumed);
  }
  if (!remaining.empty()) { throw exception(errc::invalid_payload, "Short RLE output"); }
  return output;
}
}// namespace dacoexec::detail::rle

#endif// DACOEXEC_RLE_PACKETS_HPP
