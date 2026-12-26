// Differential strict driver used by libFuzzer, native tests and the installed consumer.
#ifndef DACOEXEC_TEST_ARCHIVE_SCHEDULES_HPP
#define DACOEXEC_TEST_ARCHIVE_SCHEDULES_HPP

#include "../../src/decoder_storage.hpp"
#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <dacoexec/decoder.hpp>
#include <dacoexec/errc.hpp>
#include <dacoexec/result.hpp>
#include <span>

namespace dacoexec::test {
inline constexpr std::size_t schedule_limit = 64U << 10U;

// All codec schedules on a worker run serially. Allocate on the first
// replay and keep only the largest workspace requested by that thread.
inline auto replay_storage(std::size_t count) -> std::span<std::byte>
{
  static thread_local client::decoder_storage storage;
  return storage.acquire(count);
}

inline auto expected_archive_failure(errc code) noexcept -> bool
{
  return code == errc::invalid_archive || code == errc::invalid_frame || code == errc::invalid_payload
         || code == errc::truncated_archive || code == errc::output_limit_exceeded || code == errc::checksum_mismatch;
}

template<class Decoder, std::size_t output_limit = schedule_limit>
auto compare_schedules(std::span<std::byte const> wire,
  std::uint32_t seed,
  std::size_t split,
  std::size_t cap,
  typename Decoder::limits_type limits,
  std::span<std::byte> scratch,
  auto accepts,
  bool verified = true,
  bool require_offset = true) -> bool
{
  if (wire.size() > schedule_limit || split > wire.size() || cap > output_limit) { return false; }
  constexpr unsigned byte_bits = 8;
  std::array<std::byte, output_limit> expected{};
  std::array<std::byte, output_limit> actual{};
  Decoder decoder;
  if (!decoder.reset(limits, scratch).has_value()) { return false; }
  // DPC1 can visit five intervals per decoded byte, in addition to the wire bytes.
  // BZh can use one step per wire bit and two passes over the run records.
  auto const whole = decoder.step(wire, true, expected, (10 * schedule_limit) + (5 * output_limit));
  if (auto const *error = whole.error_if()) {
    if (!accepts(error->code_) || (require_offset && !error->has_offset_)
        || error->bit_offset_ > wire.size() * byte_bits) {
      return false;
    }
  } else if (*whole.value_if() != step_status::done) {
    return false;
  }
  auto reference = decoder.progress();
  if (reference.written_ != reference.delivered_bytes_ || (verified && reference.written_ != reference.verified_bytes_)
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
    if (!cancelled.has_value() || *cancelled.value_if() != step_status::cancelled) { return false; }
    auto const repeated = decoder.step({}, false, {}, 1);
    if (repeated.has_value() || repeated.error_if()->code_ != errc::invalid_state) { return false; }
  }
  if (!decoder.reset(limits, scratch).has_value()) { return false; }
  std::size_t end = split;
  std::size_t offset = 0;
  std::size_t written = 0;
  bool final = false;
  // Every nonempty input byte, output byte, CRC slice and transition fits
  // this bound even with an empty output page on every fourth call.
  auto const maximum = 16 * (wire.size() + cap + 1);
  constexpr std::uint32_t multiplier = 1664525U;
  constexpr std::uint32_t increment = 1013904223U;
  constexpr auto max_page = 97U;
  for (std::size_t call = 0; call < maximum; ++call) {
    seed = (multiplier * seed) + increment;
    auto const size = std::min<std::size_t>(actual.size() - written, call % 4 == 0 ? 0U : 1U + (seed % 257U));
    auto const status = decoder.step(
      wire.subspan(offset, end - offset), final, std::span(actual).subspan(written, size), 1U + (seed % 17U));
    auto current = decoder.progress();
    if (current.consumed_ > end - offset || current.written_ > size) { return false; }
    offset += current.consumed_;
    written += current.written_;
    if (current.input_bytes_ != offset || current.delivered_bytes_ != written
        || (verified && written > current.verified_bytes_) || written > current.decoded_bytes_
        || current.verified_bytes_ > current.decoded_bytes_ || current.decoded_bytes_ > current.reserved_bytes_
        || current.reserved_bytes_ > cap) {
      return false;
    }
    if (auto const *value = status.value_if()) {
      if (*value == step_status::need_input) {
        if (final || offset != end) { return false; }
        end += std::min<std::size_t>(wire.size() - end, 1U + ((seed >> byte_bits) % max_page));
        final = end == wire.size();
        continue;
      }
      if (*value == step_status::yielded || *value == step_status::need_output) { continue; }
      if (*value != step_status::done || !whole.has_value()) { return false; }
    } else if (whole.has_value() || *whole.error_if() != *status.error_if()) {
      return false;
    }
    current.consumed_ = 0;
    current.written_ = 0;
    return current == reference
           && std::ranges::equal(std::span(expected).first(produced), std::span(actual).first(written));
  }
  return false;
}

template<class Decoder, std::size_t output_limit = schedule_limit>
auto compare_archive_schedules(std::span<std::byte const> wire, std::uint32_t seed, std::size_t split, std::size_t cap)
  -> bool
{
  return compare_schedules<Decoder, output_limit>(wire,
    seed,
    split,
    cap,
    { .max_frame_size_ = schedule_limit, .max_output_bytes_ = cap },
    replay_storage(Decoder::workspace_size(schedule_limit)),
    expected_archive_failure);
}

template<class Decoder, std::size_t output_limit = schedule_limit>
auto check_archive_input(std::span<std::byte const> wire) -> bool
{
  // FNV-1a supplies a stable schedule without consuming any wire bytes.
  constexpr std::uint32_t basis = 2166136261U;
  constexpr std::uint32_t prime = 16777619U;
  constexpr std::uint32_t alternate_seed_mask = 0x9e3779b9U;
  auto seed = basis;
  for (auto value : wire) { seed = (seed ^ std::to_integer<std::uint32_t>(value)) * prime; }
  auto const split = seed % (wire.size() + 1);
  return compare_archive_schedules<Decoder, output_limit>(wire, seed, split, output_limit)
         && compare_archive_schedules<Decoder, output_limit>(
           wire, seed ^ alternate_seed_mask, wire.size() - split, seed % (output_limit + 1));
}
}// namespace dacoexec::test
#endif
