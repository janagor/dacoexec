// Compare the native writer under full and fragmented source schedules.
#ifndef DACOEXEC_FUZZ_ENCODE_SCHEDULES_HPP
#define DACOEXEC_FUZZ_ENCODE_SCHEDULES_HPP

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdlib>
#include <dacoexec/encoder.hpp>
#include <span>
#include <vector>

namespace dacoexec::test {
inline constexpr std::size_t encode_input_limit = 4096;
inline constexpr std::size_t encode_split = 257;
inline constexpr std::size_t encode_wire_limit = 65536;

auto encode_schedules(std::span<std::byte const> input, auto options) -> std::vector<std::byte>
{
  options.max_input_bytes_ = input.size();
  options.max_output_bytes_ = encode_wire_limit;
  auto run = [&](bool fragmented, std::vector<std::byte> &wire) -> encode_statistics {
    auto remaining = input;
    std::size_t reads = 0;
    auto read = [&](std::span<std::byte> page) -> read_result {
      constexpr std::array<std::size_t, 4> fragments{ 1, 7, 31, 2 };
      auto size = std::min(page.size(), remaining.size());
      if (fragmented) { size = std::min(size, fragments.at(reads % fragments.size())); }
      if (++reads > input.size() + 1) { std::abort(); }
      std::ranges::copy(remaining.first(size), page.begin());
      remaining = remaining.subspan(size);
      // The short-read schedule reports EOF only after the last nonempty read.
      return { .count_ = size, .final_ = fragmented ? size == 0 : remaining.empty() };
    };
    auto write = [&](std::span<std::byte const> bytes) -> write_result {
      if (bytes.size() > encode_wire_limit - wire.size()) { std::abort(); }
      wire.insert(wire.end(), bytes.begin(), bytes.end());
      return { .accepted_ = bytes.size() };
    };
    auto const result = encode(read, write, options);
    auto const *stats = result.value_if();
    if (!stats || stats->status_ != encode_status::complete || !remaining.empty() || stats->input_bytes_ != input.size()
        || stats->output_bytes_ != wire.size()) {
      std::abort();
    }
    return *stats;
  };
  std::vector<std::byte> full;
  std::vector<std::byte> fragmented;
  auto const first = run(false, full);
  auto const second = run(true, fragmented);
  if (full != fragmented || first.blocks_ != second.blocks_ || first.frames_ != second.frames_
      || first.members_ != second.members_) {
    std::abort();
  }
  return full;
}

// Keep the two-member gzip schedule identical in fuzz and host reference runs.
auto encode_members(std::span<std::byte const> input, auto options) -> std::vector<std::byte>
{
  if (options.block_size_ != encode_split) { return encode_schedules(input, options); }
  auto const cut = input.size() / 2;
  auto wire = encode_schedules(input.first(cut), options);
  auto const second = encode_schedules(input.subspan(cut), options);
  wire.insert(wire.end(), second.begin(), second.end());
  return wire;
}
}// namespace dacoexec::test
#endif
