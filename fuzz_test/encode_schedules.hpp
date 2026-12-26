// Compare the native writer under full and fragmented source schedules.
#ifndef DACOEXEC_FUZZ_ENCODE_SCHEDULES_HPP
#define DACOEXEC_FUZZ_ENCODE_SCHEDULES_HPP

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <dacoexec/encoder.hpp>
#include <dacoexec/result.hpp>
#include <dacoexec/trace.hpp>
#include <limits>
#include <span>
#include <vector>

namespace dacoexec::test {
inline constexpr std::size_t encode_input_limit = 4096;
inline constexpr std::size_t encode_split = 257;
inline constexpr std::size_t encode_wire_limit = 65536;

// Record the actual block decision before writing and compare its predicted
// next position to both the next decision and the finished output.
struct choice_audit
{
  std::span<std::byte const> input_;
  std::size_t next_ = 0;
  std::uint64_t position_ = 0;
  std::uint64_t blocks_ = 0;
  std::size_t trailer_ = 0;
  bool final_ = false;

  static auto lowest(trace::choice const &decision) noexcept -> std::uint64_t
  {
    constexpr auto missing = std::numeric_limits<std::uint64_t>::max();
    auto const fixed = decision.fixed_.value_or(missing);
    auto const stored = decision.stored_.value_or(missing);
    auto const dynamic = decision.dynamic_.value_or(missing);
    if (fixed == missing || stored == missing || dynamic == missing) { std::abort(); }
    std::array const costs{ fixed, stored, dynamic };
    auto const minimum = std::ranges::min(costs);
    auto const tie = std::ranges::count(costs, minimum) > 1;
    auto expected = trace::block_mode::dynamic;
    if (minimum == fixed) {
      expected = trace::block_mode::fixed;
    } else if (minimum == stored) {
      expected = trace::block_mode::stored;
    }
    auto const why = tie ? trace::reason::tie_break : trace::reason::lowest_cost;
    if (decision.mode_ != expected || decision.reason_ != why) { std::abort(); }
    return minimum;
  }

  auto operator()(trace::choice const &decision) noexcept -> trace::control
  {
    constexpr unsigned octet = 8;
    constexpr unsigned zlib_header = 16;
    constexpr unsigned gzip_header = 80;
    if (blocks_ == 0) {
      position_ = decision.bit_offset_;
      if (position_ == zlib_header) {
        trailer_ = 4;
      } else if (position_ == gzip_header) {
        constexpr std::size_t gzip_trailer = 8;
        trailer_ = gzip_trailer;
      } else if (position_ != 0) {
        std::abort();
      }
    }
    if (final_ || decision.block_ != ++blocks_ || decision.source_.begin_ != next_ || decision.source_.end_ < next_
        || decision.source_.end_ > input_.size() || decision.bit_offset_ != position_) {
      std::abort();
    }
    auto const size = static_cast<std::size_t>(decision.source_.end_) - next_;
    if (size < 3) {
      if (decision.fixed_ || decision.stored_ || decision.dynamic_ || decision.mode_ != trace::block_mode::fixed
          || decision.reason_ != trace::reason::short_input) {
        std::abort();
      }
      // Three header bits, seven for EOB and fixed-width literal codes.
      constexpr unsigned overhead = 10;
      constexpr unsigned narrow = 144;
      position_ += overhead;
      for (auto value : input_.subspan(next_, size)) {
        position_ += std::to_integer<unsigned>(value) < narrow ? octet : octet + 1U;
      }
      if (decision.final_) { position_ += (octet - (position_ % octet)) % octet; }
    } else {
      position_ += lowest(decision);
    }
    next_ += size;
    final_ = decision.final_;
    return trace::control::proceed;
  }

  auto run(auto &read, auto &write, auto options, bool fragmented) -> result<encode_statistics>
  {
    if constexpr (requires { encode(read, write, options, *this); }) {
      if (fragmented) {
        auto const observed = encode(read, write, options, *this);
        constexpr unsigned octet = 8;
        auto const *stats = observed.value_if();
        if (stats == nullptr || stats->blocks_ != blocks_ || !final_ || next_ != input_.size()
            || position_ + (trailer_ * octet) != stats->output_bytes_ * octet) {
          std::abort();
        }
        return observed;
      }
    }
    if constexpr (requires { encode_block(read, write, options); }) {
      return encode_block(read, write, options);
    } else {
      return encode(read, write, options);
    }
  }
};

auto encode_schedules(std::span<std::byte const> input, auto options, std::size_t wire_limit = encode_wire_limit)
  -> std::vector<std::byte>
{
  options.max_input_bytes_ = input.size();
  options.max_output_bytes_ = wire_limit;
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
      if (bytes.size() > wire_limit - wire.size()) { std::abort(); }
      wire.insert(wire.end(), bytes.begin(), bytes.end());
      return { .accepted_ = bytes.size() };
    };
    choice_audit audit{ .input_ = input };
    auto const result = audit.run(read, write, options, fragmented);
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
