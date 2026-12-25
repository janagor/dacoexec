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

inline auto recovery_checks() noexcept -> int
{
  rle::decoder decoder;
  std::array<std::byte, 4> scratch{};
  std::array<std::byte, 4> output{};
  constexpr std::array expected{ std::byte{ 'A' }, std::byte{ 'A' }, std::byte{ 'A' }, std::byte{ 'A' } };
  auto const input = std::as_bytes(std::span(repeat_wire));
  if (decoder.reset({ 5, 4 }, scratch).error_if()->code_ != errc::capacity_exceeded) { return 3; }
  if (decoder.step({}, false, {}, 1).error_if()->code_ != errc::invalid_state) { return 4; }
  if (!decoder.reset({ 4, 3 }, scratch).has_value()) { return 5; }
  auto const limited = decoder.step(input, true, output, 64);
  if (!limited.error_if() || limited.error_if()->code_ != errc::output_limit_exceeded || decoder.progress().written_) {
    return 6;
  }
  if (!decoder.reset({ 4, 4 }, scratch).has_value()) { return 7; }
  auto const truncated = decoder.step(input.first(22), true, output, 64);
  if (!truncated.error_if() || truncated.error_if()->code_ != errc::truncated_archive) { return 8; }
  auto damaged = repeat_wire;
  damaged[17] ^= 1U;
  if (!decoder.reset({ 4, 4 }, scratch).has_value()) { return 9; }
  auto const bad = decoder.step(std::as_bytes(std::span(damaged)), true, output, 64);
  if (!bad.error_if() || bad.error_if()->code_ != errc::checksum_mismatch || !bad.error_if()->has_offset_
      || bad.error_if()->bit_offset_ != 136 || decoder.progress().written_ || decoder.progress().verified_bytes_) {
    return 10;
  }
  if (!decoder.reset({ 4, 4 }, scratch).has_value()) { return 11; }
  auto const good = decoder.step(input, true, output, 64);
  if (!good.value_if() || *good.value_if() != step_status::done || output != expected
      || decoder.progress().delivered_bytes_ != 4) {
    return 12;
  }
  if (!decoder.reset({ 4, 0 }, scratch).has_value()) { return 13; }
  auto const empty = decoder.step(std::as_bytes(std::span(empty_wire)), true, {}, 64);
  if (!empty.value_if() || *empty.value_if() != step_status::done || decoder.progress().delivered_bytes_) { return 14; }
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
  for (work_quota work = 1; work <= 8; ++work) {
    for (unsigned stop = 0; stop < max_steps; ++stop) {
      if (!decoder.reset({ 4, 4 }, scratch).has_value()) { return 15; }
      std::size_t offset = 0;
      bool complete = false;
      for (unsigned call = 0; call < stop; ++call) {
        auto const index = call % 2;
        auto page = std::span(pages).subspan(index, 1);
        auto output = std::span(outputs).subspan(index, 1);
        auto const count = std::min<std::size_t>(1, input.size() - offset);
        if (count) { page.front() = input.subspan(offset).front(); }
        auto const status =
          decoder.step(page.first(count), offset + count == input.size(), output.first(call % 3 == 0 ? 0 : 1), work);
        pages.fill(std::byte{});
        auto const progress = decoder.progress();
        if (!status.value_if() || progress.consumed_ > count || progress.written_ > 1) { return 16; }
        offset += progress.consumed_;
        if (progress.written_ && output.front() != std::byte{ 'A' }) { return 17; }
        outputs.fill(std::byte{});
        if (*status.value_if() == step_status::done) {
          if (progress.delivered_bytes_ != 4 || offset != input.size()) { return 18; }
          complete = true;
          break;
        }
      }
      if (complete) { break; }
      if (stop + 1 == max_steps) { return 19; }
      auto const progress = decoder.progress();
      auto const cancelled = decoder.cancel();
      if (!cancelled.value_if() || *cancelled.value_if() != step_status::cancelled
          || decoder.progress().delivered_bytes_ != progress.delivered_bytes_
          || decoder.progress().input_bytes_ != offset) {
        return 20;
      }
    }
  }
  return 0;
}
}// namespace dacoexec::test
#endif
