// Standalone strict probes shared with the allocation and source mutation tests.
#ifndef DACOEXEC_TEST_STRICT_RLE_CASES_HPP
#define DACOEXEC_TEST_STRICT_RLE_CASES_HPP

#include <algorithm>
#include <array>
#include <cstddef>
#include <dacoexec/rle/decoder.hpp>
#include <span>
#include <type_traits>

namespace dacoexec::test {
static_assert(rle::decoder_revision == 1);
static_assert(!std::is_copy_constructible_v<rle::decoder>);
static_assert(std::is_nothrow_default_constructible_v<rle::decoder>);

// Hand-packed repeat.drl and empty.drl from test/fixtures/rle.
inline constexpr std::array<unsigned char, 36>
  repeat_wire{ 'D', 'R', 'L', '1', 0, 0, 0, 0, 1, 4, 0, 0, 0, 2, 0, 0, 0, 0xf1, 8, 0x0d, 0x9b, 0x81, 'A', 0xff };
inline constexpr std::array<unsigned char, 21> empty_wire{ 'D', 'R', 'L', '1', 0, 0, 0, 0, 0xff };

// Exit codes are assertion identities used by test/mutation/manifest.json.
namespace probe_error {
  inline constexpr int workspace = 3;
  inline constexpr int inactive = 4;
  inline constexpr int limit_reset = 5;
  inline constexpr int limit = 6;
  inline constexpr int truncated_reset = 7;
  inline constexpr int truncated = 8;
  inline constexpr int checksum_reset = 9;
  inline constexpr int checksum = 10;
  inline constexpr int exact_reset = 11;
  inline constexpr int exact_cap = 12;
  inline constexpr int empty_reset = 13;
  inline constexpr int empty = 14;
  inline constexpr int fragment_reset = 15;
  inline constexpr int page_count = 16;
  inline constexpr int fragment_byte = 17;
  inline constexpr int full_count = 18;
  inline constexpr int termination = 19;
  inline constexpr int cancellation = 20;
  inline constexpr int crc_reset = 24;
  inline constexpr int crc_expansion = 25;
  inline constexpr int crc_slice = 26;
  inline constexpr int crc_cancellation = 27;
  inline constexpr int crc_retry = 28;
  inline constexpr int invalid_frame_limit = 29;
}// namespace probe_error

inline auto recovery_checks() noexcept -> int
{
  rle::decoder decoder;
  std::array<std::byte, 4> scratch{};
  std::array<std::byte, 4> output{};
  constexpr std::array expected{ std::byte{ 'A' }, std::byte{ 'A' }, std::byte{ 'A' }, std::byte{ 'A' } };
  auto const input = std::as_bytes(std::span(repeat_wire));
  constexpr std::size_t checksum_offset = 17;
  constexpr auto bits_per_byte = 8U;
  constexpr auto spare = 5U;
  constexpr std::size_t max_frame = 16U << 20U;
  for (auto bound : { std::size_t{ 0 }, max_frame + 1 }) {
    // An invalid reset must also invalidate an already active session.
    if (!decoder.reset({ .max_frame_size_ = scratch.size() }, scratch).has_value()) { return probe_error::limit_reset; }
    auto const invalid = decoder.reset({ .max_frame_size_ = bound }, scratch);
    if (invalid.has_value() || invalid.error_if()->code_ != errc::invalid_argument) {
      return probe_error::invalid_frame_limit;
    }
    auto const stopped = decoder.step(input, true, output, 1);
    if (stopped.has_value() || stopped.error_if()->code_ != errc::invalid_state || decoder.progress().consumed_ != 0) {
      return probe_error::inactive;
    }
  }
  auto const capacity = decoder.reset({ .max_frame_size_ = scratch.size() + 1, .max_output_bytes_ = 4 }, scratch);
  if (capacity.has_value() || capacity.error_if()->code_ != errc::capacity_exceeded) { return probe_error::workspace; }
  auto const inactive = decoder.step({}, false, {}, 1);
  if (inactive.has_value() || inactive.error_if()->code_ != errc::invalid_state) { return probe_error::inactive; }
  if (!decoder.reset({ .max_frame_size_ = scratch.size(), .max_output_bytes_ = spare }, scratch).has_value()) {
    return probe_error::truncated_reset;
  }
  auto const truncated = decoder.step(input.first(22), true, output, 64);
  if (truncated.has_value() || truncated.error_if()->code_ != errc::truncated_archive) {
    return probe_error::truncated;
  }
  auto damaged = repeat_wire;
  std::get<checksum_offset>(damaged) ^= 1U;
  if (!decoder.reset({ .max_frame_size_ = scratch.size(), .max_output_bytes_ = spare }, scratch).has_value()) {
    return probe_error::checksum_reset;
  }
  auto const bad = decoder.step(std::as_bytes(std::span(damaged)), true, output, 64);
  if (bad.has_value() || bad.error_if()->code_ != errc::checksum_mismatch || !bad.error_if()->has_offset_
      || bad.error_if()->bit_offset_ != checksum_offset * bits_per_byte || decoder.progress().written_ != 0
      || decoder.progress().verified_bytes_ != 0) {
    return probe_error::checksum;
  }
  constexpr std::size_t body_start = 21;
  for (auto budget : { 3U, 0U }) {
    if (!decoder.reset({ .max_frame_size_ = scratch.size(), .max_output_bytes_ = budget }, scratch).has_value()) {
      return probe_error::limit_reset;
    }
    auto const limited = decoder.step(input, true, output, 64);
    auto const progress = decoder.progress();
    if (limited.has_value() || limited.error_if()->code_ != errc::output_limit_exceeded
        || progress.consumed_ != body_start || progress.input_bytes_ != body_start || progress.reserved_bytes_ != 0
        || progress.decoded_bytes_ != 0 || progress.verified_bytes_ != 0 || progress.written_ != 0
        || progress.delivered_bytes_ != 0) {
      return probe_error::limit;
    }
  }
  // Recover from the zero budget by decoding the same input at its exact cap.
  if (!decoder.reset({ .max_frame_size_ = scratch.size(), .max_output_bytes_ = 4 }, scratch).has_value()) {
    return probe_error::exact_reset;
  }
  auto const good = decoder.step(input, true, output, 64);
  if (!good.has_value() || *good.value_if() != step_status::done || output != expected
      || decoder.progress().delivered_bytes_ != 4) {
    return probe_error::exact_cap;
  }
  if (!decoder.reset({ .max_frame_size_ = scratch.size(), .max_output_bytes_ = 0 }, scratch).has_value()) {
    return probe_error::empty_reset;
  }
  auto const empty = decoder.step(std::as_bytes(std::span(empty_wire)), true, {}, 64);
  if (!empty.has_value() || *empty.value_if() != step_status::done || decoder.progress().delivered_bytes_ != 0) {
    return probe_error::empty;
  }
  return 0;
}

inline auto checksum_cancellation_checks() noexcept -> int
{
  // Hand-packed RAW frame of 4097 zero bytes. Python zlib.crc32(bytes(4097))
  // gives 0xb875d37f. The last byte requires a second CRC slice.
  constexpr std::size_t size = 4097;
  constexpr std::size_t frame_header_size = 13;
  constexpr unsigned char end_tag = 0xff;
  constexpr std::array<unsigned char, 21> prefix{
    'D', 'R', 'L', '1', 0, 0, 0, 0, 0, 1, 0x10, 0, 0, 1, 0x10, 0, 0, 0x7f, 0xd3, 0x75, 0xb8
  };
  constexpr auto end = prefix.size() + size;
  std::array<unsigned char, end + frame_header_size> wire{};
  std::ranges::copy(prefix, wire.begin());
  std::get<end>(wire) = end_tag;
  auto const input = std::as_bytes(std::span(wire));
  std::array<std::byte, size> scratch{};
  std::array<std::byte, size> output{};
  constexpr auto marker = std::byte{ 1 };
  output.fill(marker);
  rle::decoder decoder;
  constexpr rle::limits limits{ .max_frame_size_ = size, .max_output_bytes_ = size };
  if (!decoder.reset(limits, scratch).has_value()) { return probe_error::crc_reset; }

  // Archive header, frame header and two RAW copies.
  auto const expanded = decoder.step(input, true, output, 4);
  if (!expanded.has_value() || *expanded.value_if() != step_status::yielded || decoder.progress().consumed_ != end
      || decoder.progress().decoded_bytes_ != size) {
    return probe_error::crc_expansion;
  }
  auto const partial = decoder.step(input.subspan(end), true, output, 1);
  auto const progress = decoder.progress();
  if (!partial.has_value() || *partial.value_if() != step_status::yielded || progress.consumed_ != 0
      || progress.written_ != 0 || progress.verified_bytes_ != 0 || progress.delivered_bytes_ != 0
      || progress.frames_ != 0) {
    return probe_error::crc_slice;
  }
  auto const stopped = decoder.cancel();
  if (!stopped.has_value() || *stopped.value_if() != step_status::cancelled || decoder.progress() != progress
      || !std::ranges::all_of(output, [](std::byte value) -> bool { return value == marker; })) {
    return probe_error::crc_cancellation;
  }
  if (!decoder.reset(limits, scratch).has_value()) { return probe_error::crc_reset; }
  auto const completed = decoder.step(input, true, output, 16);
  if (!completed.has_value() || *completed.value_if() != step_status::done || decoder.progress().written_ != size
      || decoder.progress().verified_bytes_ != size || decoder.progress().delivered_bytes_ != size
      || !std::ranges::all_of(output, [](std::byte value) -> bool { return value == std::byte{}; })) {
    return probe_error::crc_retry;
  }
  return 0;
}

// Cancel at every transition on the short example, including before CRC
// verification and during drain. Rotate caller buffers and poison old bytes.
inline auto fragmentation_checks() noexcept -> int
{
  rle::decoder decoder;
  std::array<std::byte, 4> scratch{};
  auto const input = std::as_bytes(std::span(repeat_wire));
  std::array<std::byte, 2> pages{};
  std::array<std::byte, 2> outputs{};
  constexpr unsigned max_steps = 128;
  constexpr work_quota max_work = 8;
  for (work_quota work = 1; work <= max_work; ++work) {
    for (unsigned stop = 0; stop < max_steps; ++stop) {
      if (!decoder.reset({ .max_frame_size_ = scratch.size(), .max_output_bytes_ = 4 }, scratch).has_value()) {
        return probe_error::fragment_reset;
      }
      std::size_t offset = 0;
      bool complete = false;
      for (unsigned call = 0; call < stop; ++call) {
        auto const index = call % 2;
        auto page = std::span(pages).subspan(index, 1);
        auto output = std::span(outputs).subspan(index, 1);
        auto const count = std::min<std::size_t>(1, input.size() - offset);
        if (count != 0) { page.front() = input.subspan(offset).front(); }
        auto const status =
          decoder.step(page.first(count), offset + count == input.size(), output.first(call % 3 == 0 ? 0 : 1), work);
        pages.fill(std::byte{});
        auto const progress = decoder.progress();
        if (!status.has_value() || progress.consumed_ > count || progress.written_ > 1) {
          return probe_error::page_count;
        }
        offset += progress.consumed_;
        if (progress.written_ != 0 && output.front() != std::byte{ 'A' }) { return probe_error::fragment_byte; }
        outputs.fill(std::byte{});
        if (*status.value_if() == step_status::done) {
          if (progress.delivered_bytes_ != 4 || offset != input.size()) { return probe_error::full_count; }
          complete = true;
          break;
        }
      }
      if (complete) { break; }
      if (stop + 1 == max_steps) { return probe_error::termination; }
      auto const progress = decoder.progress();
      auto const cancelled = decoder.cancel();
      if (!cancelled.has_value() || *cancelled.value_if() != step_status::cancelled
          || decoder.progress().delivered_bytes_ != progress.delivered_bytes_
          || decoder.progress().input_bytes_ != offset) {
        return probe_error::cancellation;
      }
    }
  }
  return checksum_cancellation_checks();
}
}// namespace dacoexec::test
#endif
