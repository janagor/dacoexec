// Differential strict driver used by libFuzzer, native tests and the installed consumer.
#ifndef DACOEXEC_TEST_RLE_SCHEDULES_HPP
#define DACOEXEC_TEST_RLE_SCHEDULES_HPP

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <dacoexec/decoder.hpp>
#include <dacoexec/errc.hpp>
#include <dacoexec/result.hpp>
#include <dacoexec/rle_decoder.hpp>
#include <span>

namespace dacoexec::test {
inline constexpr std::size_t schedule_limit = 64U << 10U;

inline auto expected_rle_failure(errc code) noexcept -> bool
{
  return code == errc::invalid_archive || code == errc::invalid_frame || code == errc::invalid_payload
         || code == errc::truncated_archive || code == errc::output_limit_exceeded || code == errc::checksum_mismatch;
}

inline auto compare_rle_schedules(std::span<std::byte const> wire,
  std::uint32_t seed,
  std::size_t split,
  std::size_t cap) noexcept -> bool
{
  if (wire.size() > schedule_limit || split > wire.size() || cap > schedule_limit) { return false; }
  std::array<std::byte, schedule_limit> scratch;
  std::array<std::byte, schedule_limit> expected;
  std::array<std::byte, schedule_limit> actual;
  rle::decoder decoder;
  rle::limits const limits{ .max_frame_size_ = scratch.size(), .max_output_bytes_ = cap };
  if (!decoder.reset(limits, scratch).has_value()) { return false; }
  auto const whole = decoder.step(wire, true, expected, 4 * schedule_limit);
  if (auto const *error = whole.error_if()) {
    if (!expected_rle_failure(error->code_) || !error->has_offset_ || error->bit_offset_ > wire.size() * 8) {
      return false;
    }
  } else if (*whole.value_if() != step_status::done) {
    return false;
  }
  auto reference = decoder.progress();
  if (reference.written_ != reference.delivered_bytes_ || reference.written_ != reference.verified_bytes_
      || reference.reserved_bytes_ > cap || reference.input_bytes_ != reference.consumed_
      || reference.complete_ != whole.has_value()) {
    return false;
  }
  auto const produced = reference.written_;
  reference.consumed_ = 0;
  reference.written_ = 0;

  // Interrupt a quota-limited session before replaying in the same decoder.
  if (!decoder.reset(limits, scratch).has_value()) { return false; }
  auto const initial = decoder.step(wire.first(split), false, {}, 1U + (seed % 7U));
  if (initial.has_value()) {
    auto const cancelled = decoder.cancel();
    if (!cancelled.value_if() || *cancelled.value_if() != step_status::cancelled) { return false; }
    auto const repeated = decoder.step({}, false, {}, 1);
    if (!repeated.error_if() || repeated.error_if()->code_ != errc::invalid_state) { return false; }
  }
  if (!decoder.reset(limits, scratch).has_value()) { return false; }
  std::size_t end = split;
  std::size_t offset = 0;
  std::size_t written = 0;
  bool final = false;
  // Every nonempty input byte, output byte, CRC slice and transition fits
  // this bound even with an empty output page on every fourth call.
  auto const maximum = 16 * (wire.size() + cap + 1);
  for (std::size_t call = 0; call < maximum; ++call) {
    seed = 1664525U * seed + 1013904223U;
    auto const size = std::min<std::size_t>(actual.size() - written, call % 4 == 0 ? 0U : 1U + (seed % 257U));
    auto const status = decoder.step(
      wire.subspan(offset, end - offset), final, std::span(actual).subspan(written, size), 1U + (seed % 17U));
    auto current = decoder.progress();
    if (current.consumed_ > end - offset || current.written_ > size) { return false; }
    offset += current.consumed_;
    written += current.written_;
    if (current.input_bytes_ != offset || current.delivered_bytes_ != written || written > current.verified_bytes_
        || current.verified_bytes_ > current.decoded_bytes_ || current.decoded_bytes_ > current.reserved_bytes_
        || current.reserved_bytes_ > cap) {
      return false;
    }
    if (auto const *value = status.value_if()) {
      if (*value == step_status::need_input) {
        if (final || offset != end) { return false; }
        end += std::min<std::size_t>(wire.size() - end, 1U + ((seed >> 8U) % 97U));
        final = end == wire.size();
        continue;
      }
      if (*value == step_status::yielded || *value == step_status::need_output) { continue; }
      if (*value != step_status::done || !whole.has_value()) { return false; }
    } else if (!whole.error_if() || *whole.error_if() != *status.error_if()) {
      return false;
    }
    current.consumed_ = 0;
    current.written_ = 0;
    return current == reference
           && std::ranges::equal(std::span(expected).first(produced), std::span(actual).first(written));
  }
  return false;
}

inline auto check_rle_input(std::span<std::byte const> wire) noexcept -> bool
{
  // FNV-1a supplies a stable schedule without consuming any wire bytes.
  std::uint32_t seed = 2166136261U;
  for (auto value : wire) { seed = (seed ^ std::to_integer<std::uint32_t>(value)) * 16777619U; }
  auto const split = seed % (wire.size() + 1);
  return compare_rle_schedules(wire, seed, split, schedule_limit)
         && compare_rle_schedules(wire, seed ^ 0x9e3779b9U, wire.size() - split, seed % (schedule_limit + 1));
}
}// namespace dacoexec::test
#endif
