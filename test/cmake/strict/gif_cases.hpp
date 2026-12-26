#ifndef DACOEXEC_TEST_GIF_CASES_HPP
#define DACOEXEC_TEST_GIF_CASES_HPP
#include <dacoexec/gif_decoder.hpp>

namespace dacoexec::test {
// NOLINTBEGIN(cppcoreguidelines-avoid-magic-numbers,readability-magic-numbers) GIF wire offsets, budgets and mutation
// exits.
inline auto gif_fixture() noexcept -> std::array<std::byte, 35>
{
  // 1x1 canvas, black/white global palette, one image. At byte 31
  // the low three bits are clear (4), followed by black (0) and end (5).
  // clang-format off
  constexpr std::array<unsigned char,35> data{
    'G','I','F','8','7','a',1,0,1,0,128,0,0,
    0,0,0,255,255,255,
    0x2c,0,0,0,0,1,0,1,0,0,2,2,0x44,1,0,0x3b};
  // clang-format on
  std::array<std::byte, data.size()> file{};
  std::ranges::copy(std::as_bytes(std::span(data)), file.begin());
  return file;
}

inline auto gif_restore_checks(gif::decoder &decoder) noexcept -> bool
{
  auto const file = gif_fixture();
  std::array<std::byte, 4> canvas{};
  std::array<std::byte, 4> previous{};
  std::array<std::byte, 4> output{};
  // Disposal 3, transparent index 1. Save transparent black, draw
  // opaque black, and restore the exact region on the following call.
  constexpr std::array<unsigned char, 8> control{ 0x21, 0xf9, 4, 13, 0, 0, 1, 0 };
  for (auto size : { 4U, 3U, 4U }) {
    canvas.fill(std::byte{ 0xac });
    previous.fill(std::byte{ 0x9d });
    if (!decoder.reset({}, canvas, std::span(previous).first(size)).has_value()
        || !decoder.step(std::span(file).first(19), false, output, 128).has_value()
        || !decoder.step(std::as_bytes(std::span(control)), false, output, 128).has_value()) {
      return false;
    }
    auto const frame = decoder.step(std::span(file).subspan(19), true, output, 128);
    if (size < 4) {
      if (frame.error_if() == nullptr || frame.error_if()->field_ != field::workspace) { return false; }
      continue;
    }
    if (!frame.has_value() || *frame.value_if() != gif::status::frame || output.back() != std::byte{ 255 }
        || previous != std::array<std::byte, 4>{}) {
      return false;
    }
    auto const end = decoder.step(std::span(file).last(1), true, {}, 128);
    if (!end.has_value() || *end.value_if() != gif::status::done || canvas != previous) { return false; }
  }
  return true;
}

inline auto gif_checks() noexcept -> int
{
  std::array<std::byte, 4> canvas{};
  std::array<std::byte, 4> output{};
  gif::decoder decoder;
  auto file = gif_fixture();
  if (!decoder.reset({}, canvas).has_value() || !decoder.cancel().has_value()
      || decoder.step(file, true, output, 1).has_value()) {
    return 102;
  }
  file.at(31) = std::byte{ 0x2c };
  if (!decoder.reset({}, canvas).has_value()) { return 103; }
  auto const damaged = decoder.step(file, true, output, 128);
  if (damaged.error_if() == nullptr || damaged.error_if()->field_ != field::plain_size) { return 104; }
  file.at(31) = std::byte{ 0x44 };
  for (auto const count : { 0, 4096 }) {
    canvas.fill(std::byte{ 0xcd });
    output.fill(std::byte{ 0xed });
    if (!decoder.reset({ .max_output_bytes_ = 4 }, canvas).has_value()) { return 103; }
    auto const first = decoder.step(std::span(file).first(19), false, output, 128);
    if (!first.has_value() || *first.value_if() != gif::status::need_input) { return 105; }
    std::array const comment{ std::byte{ 0x21 }, std::byte{ 0xfe }, std::byte{ 0 } };
    for (int i = 0; i < count; ++i) {
      auto const event = decoder.step(comment, false, output, 128);
      if (!event.has_value() || *event.value_if() != gif::status::need_input) { return 105; }
    }
    auto const frame = decoder.step(std::span(file).subspan(19), true, output, 128);
    if (!frame.has_value() || *frame.value_if() != gif::status::frame || decoder.progress().verified_bytes_ != 0
        || canvas != output || output.front() != std::byte{} || output.back() != std::byte{ 255 }) {
      return 106;
    }
    auto const end = decoder.step(std::span(file).last(1), true, {}, 128);
    if (!end.has_value() || *end.value_if() != gif::status::done || decoder.progress().verified_bytes_ != 4) {
      return 107;
    }
  }
  return gif_restore_checks(decoder) ? 0 : 108;
}

// NOLINTEND(cppcoreguidelines-avoid-magic-numbers,readability-magic-numbers)
}// namespace dacoexec::test
#endif
