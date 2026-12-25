//! Finite differential schedules for the DEFLATE family, including damaged inputs.
#ifndef DACOEXEC_TEST_STREAM_SCHEDULES_HPP
#define DACOEXEC_TEST_STREAM_SCHEDULES_HPP

#include <algorithm>
#include <array>
#include <concepts>
#include <cstddef>
#include <cstdint>
#include <dacoexec/decoder.hpp>
#include <dacoexec/deflate_decoder.hpp>
#include <dacoexec/errc.hpp>
#include <span>

namespace dacoexec::test {
inline constexpr std::size_t stream_limit = 64U << 10U;

template<class Decoder>
auto compare_stream(std::span<std::byte const> wire, std::uint32_t seed, std::size_t split, std::size_t cap) noexcept
  -> bool
{
  if (wire.size() > stream_limit || cap > stream_limit || split > wire.size()) { return false; }
  constexpr bool raw = std::same_as<Decoder, deflate::decoder>;
  constexpr unsigned byte_bits = 8;
  std::array<std::byte, stream_limit> expected{};
  std::array<std::byte, stream_limit> actual{};
  Decoder decoder;
  // Even singleton codes, empty blocks and one-byte drains fit this budget.
  auto const maximum = static_cast<work_quota>(64 * (wire.size() + cap + 1));
  if (!decoder.reset({ .max_output_bytes_ = cap }).has_value()) { return false; }
  auto const whole = decoder.step(wire, true, expected, maximum);
  if (auto const *error = whole.error_if()) {
    auto const code = error->code_;
    if (!error->has_offset_ || error->bit_offset_ > wire.size() * byte_bits) { return false; }
    if (code != errc::invalid_payload && code != errc::truncated_input && code != errc::output_limit_exceeded
        && (raw
            || (code != errc::invalid_archive && code != errc::unsupported_coder && code != errc::checksum_mismatch))) {
      return false;
    }
  } else if (*whole.value_if() != step_status::done) {
    return false;
  }
  auto reference = decoder.progress();
  auto const produced = reference.written_;
  if (produced != reference.delivered_bytes_ || reference.input_bytes_ != reference.consumed_
      || reference.complete_ != whole.has_value() || (raw && reference.verified_bytes_ != 0)
      || (!raw && whole.has_value() && reference.verified_bytes_ != produced)) {
    return false;
  }
  reference.consumed_ = 0;
  reference.written_ = 0;
  auto const reset = [&]() noexcept -> bool { return decoder.reset({ .max_output_bytes_ = cap }).has_value(); };
  if (!reset()) { return false; }
  auto const interrupted = decoder.step(wire.first(split), false, {}, 1U + (seed % 31U));
  if (interrupted.has_value()) {
    auto const cancelled = decoder.cancel();
    if (!cancelled.has_value() || *cancelled.value_if() != step_status::cancelled) { return false; }
    auto const repeated = decoder.step({}, false, {}, 1);
    if (repeated.has_value() || repeated.error_if()->code_ != errc::invalid_state) { return false; }
  }
  if (!reset()) { return false; }
  std::size_t offset = 0;
  std::size_t end = split;
  std::size_t written = 0;
  bool final = false;
  constexpr std::uint32_t multiplier = 1664525U;
  constexpr std::uint32_t increment = 1013904223U;
  constexpr auto max_page = 97U;
  for (work_quota call = 0; call < maximum; ++call) {
    seed = (multiplier * seed) + increment;
    auto const size = std::min<std::size_t>(actual.size() - written, call % 4 == 0 ? 0U : 1U + (seed % 257U));
    auto const step = decoder.step(
      wire.subspan(offset, end - offset), final, std::span(actual).subspan(written, size), 1U + (seed % 17U));
    auto progress = decoder.progress();
    if (progress.consumed_ > end - offset || progress.written_ > size) { return false; }
    offset += progress.consumed_;
    written += progress.written_;
    if (progress.input_bytes_ != offset || progress.bit_offset_ > offset * byte_bits
        || progress.delivered_bytes_ != written || progress.verified_bytes_ > written
        || written > progress.decoded_bytes_ || progress.decoded_bytes_ > progress.reserved_bytes_
        || progress.reserved_bytes_ > cap || written > produced) {
      return false;
    }
    if (auto const *status = step.value_if()) {
      if (*status == step_status::need_input) {
        if (final || offset != end) { return false; }
        end += std::min<std::size_t>(wire.size() - end, 1U + ((seed >> byte_bits) % max_page));
        final = end == wire.size();
        continue;
      }
      if (*status == step_status::yielded || *status == step_status::need_output) { continue; }
      if (*status != step_status::done || !whole.has_value()) { return false; }
    } else if (whole.has_value() || *whole.error_if() != *step.error_if()) {
      return false;
    }
    progress.consumed_ = 0;
    progress.written_ = 0;
    return progress == reference
           && std::ranges::equal(std::span(expected).first(produced), std::span(actual).first(written));
  }
  return false;
}

template<class Decoder> auto check_stream(std::span<std::byte const> wire) noexcept -> bool
{
  if (wire.size() > stream_limit) { return false; }
  constexpr std::uint32_t basis = 2166136261U;
  constexpr std::uint32_t prime = 16777619U;
  constexpr std::uint32_t alternate = 0x9e3779b9U;
  auto seed = basis;
  for (auto value : wire) { seed = (seed ^ std::to_integer<std::uint32_t>(value)) * prime; }
  auto const split = seed % (wire.size() + 1);
  return compare_stream<Decoder>(wire, seed, split, stream_limit)
         && compare_stream<Decoder>(wire, seed ^ alternate, wire.size() - split, seed % (stream_limit + 1));
}
}// namespace dacoexec::test
#endif
