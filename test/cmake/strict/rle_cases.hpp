// Standalone strict probes shared with the allocation and source mutation tests.
#ifndef DACOEXEC_TEST_STRICT_RLE_CASES_HPP
#define DACOEXEC_TEST_STRICT_RLE_CASES_HPP

#include <algorithm>
#include <array>
#include <cstddef>
#include <dacoexec/rle_decoder.hpp>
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
  auto const capacity = decoder.reset({ .max_frame_size_ = scratch.size() + 1, .max_output_bytes_ = 4 }, scratch);
  if (capacity.has_value() || capacity.error_if()->code_ != errc::capacity_exceeded) { return probe_error::workspace; }
  auto const inactive = decoder.step({}, false, {}, 1);
  if (inactive.has_value() || inactive.error_if()->code_ != errc::invalid_state) { return probe_error::inactive; }
  if (!decoder.reset({ .max_frame_size_ = scratch.size(), .max_output_bytes_ = 3 }, scratch).has_value()) {
    return probe_error::limit_reset;
  }
  auto const limited = decoder.step(input, true, output, 64);
  if (limited.has_value() || limited.error_if()->code_ != errc::output_limit_exceeded
      || decoder.progress().written_ != 0) {
    return probe_error::limit;
  }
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
  return 0;
}
}// namespace dacoexec::test
#endif
