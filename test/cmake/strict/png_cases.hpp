#ifndef DACOEXEC_TEST_PNG_CASES_HPP
#define DACOEXEC_TEST_PNG_CASES_HPP
#include <algorithm>
#include <array>
#include <cstddef>
#include <dacoexec/png/decoder.hpp>
#include <span>

namespace dacoexec::test {
// NOLINTBEGIN(cppcoreguidelines-avoid-magic-numbers,readability-magic-numbers) Wire fixtures and designated mutation
// exits. A 1x1 RGB8 image containing the three sample bytes 'a', 'b', 'c'. IDAT starts at 33 and IEND starts at 57. See
// test/interop/png_image.py.
inline auto png_fixture() noexcept -> std::array<std::byte, 69>
{
  // clang-format off
  constexpr std::array<unsigned char, 69> data = {
    0x89, 0x50, 0x4e, 0x47, 0x0d, 0x0a, 0x1a, 0x0a, 0x00, 0x00, 0x00, 0x0d,
    0x49, 0x48, 0x44, 0x52, 0x00, 0x00, 0x00, 0x01, 0x00, 0x00, 0x00, 0x01,
    0x08, 0x02, 0x00, 0x00, 0x00, 0x90, 0x77, 0x53, 0xde, 0x00, 0x00, 0x00,
    0x0c, 0x49, 0x44, 0x41, 0x54, 0x78, 0x9c, 0x63, 0x48, 0x4c, 0x4a, 0x06,
    0x00, 0x02, 0x4e, 0x01, 0x27, 0xc0, 0x61, 0x9e, 0x19, 0x00, 0x00, 0x00,
    0x00, 0x49, 0x45, 0x4e, 0x44, 0xae, 0x42, 0x60, 0x82
  };
  // clang-format on
  std::array<std::byte, 69> wire{};
  static_assert(data.size() == wire.size());
  std::ranges::copy(std::as_bytes(std::span(data)), wire.begin());
  return wire;
}

inline auto png_checks() noexcept -> int
{
  auto fixture = png_fixture();
  auto const info = png::inspect(fixture);
  if (!info.has_value() || info.value_if()->workspace_bytes_ != 7 || info.value_if()->pixel_bytes_ != 3) { return 116; }
  png::decoder decoder;
  std::array<std::byte, 7> scratch{};
  std::array<std::byte, 3> output{};
  scratch.fill(std::byte{ 0xAC });
  if (!decoder.reset({}, scratch).has_value() || !decoder.cancel().has_value()
      || decoder.step(fixture, true, output, 1).has_value()) {
    return 117;
  }
  for (bool const damage : { true, false }) {
    if (damage) { fixture.back() ^= std::byte{ 1 }; }
    if (!decoder.reset({ .max_output_bytes_ = 3 }, scratch).has_value()) { return 118; }
    output.fill(std::byte{ 0xAC });
    auto const status = decoder.step(fixture, true, output, 512);
    if (damage) {
      if (status.error_if() == nullptr || status.error_if()->code_ != errc::checksum_mismatch
          || decoder.progress().verified_bytes_ != 0) {
        return 119;
      }
      fixture.back() ^= std::byte{ 1 };
    } else if (!status.has_value() || *status.value_if() != step_status::done || decoder.progress().verified_bytes_ != 3
               || decoder.progress().input_bytes_ != fixture.size() || output.front() != std::byte{ 'a' }
               || output.back() != std::byte{ 'c' }) {
      return 120;
    }
  }
  // Same width and samples repeated 4096 times. The exact seven-byte workspace
  // is reused with dirty contents and a one-row output page.
  // clang-format off
  constexpr std::array<unsigned char, 101> tall = {
    0x89, 0x50, 0x4e, 0x47, 0x0d, 0x0a, 0x1a, 0x0a, 0x00, 0x00, 0x00, 0x0d,
    0x49, 0x48, 0x44, 0x52, 0x00, 0x00, 0x00, 0x01, 0x00, 0x00, 0x10, 0x00,
    0x08, 0x02, 0x00, 0x00, 0x00, 0x3c, 0xf5, 0x1c, 0xb5, 0x00, 0x00, 0x00,
    0x2c, 0x49, 0x44, 0x41, 0x54, 0x78, 0x9c, 0xed, 0xc3, 0x31, 0x0d, 0x00,
    0x00, 0x08, 0x03, 0xb0, 0x59, 0x85, 0xf9, 0xf7, 0x80, 0x0c, 0x9e, 0x36,
    0x69, 0x66, 0x1b, 0x55, 0x55, 0x55, 0x55, 0x55, 0x55, 0x55, 0x55, 0x55,
    0x55, 0x55, 0x55, 0x55, 0x55, 0x55, 0xf5, 0xf5, 0x01, 0x95, 0xfe, 0x61,
    0x0f, 0xd9, 0x14, 0x10, 0x50, 0x00, 0x00, 0x00, 0x00, 0x49, 0x45, 0x4e,
    0x44, 0xae, 0x42, 0x60, 0x82
  };
  // clang-format on
  auto input = std::as_bytes(std::span<unsigned char const>(tall));
  if (!decoder.reset({ .max_workspace_bytes_ = scratch.size() }, scratch).has_value()) { return 121; }
  for (unsigned row = 0; row <= 4096; ++row) {
    auto const status = decoder.step(input, true, output, 512);
    if (!status.has_value()) { return 122; }
    auto const progress = decoder.progress();
    input = input.subspan(progress.consumed_);
    if (progress.written_ != 0
        && (progress.written_ != 3 || output.front() != std::byte{ 'a' } || output.back() != std::byte{ 'c' })) {
      return 123;
    }
    if (*status.value_if() == step_status::done) {
      return input.empty() && progress.verified_bytes_ == 3ULL * 4096 ? 0 : 124;
    }
  }
  return 125;
}

// NOLINTEND(cppcoreguidelines-avoid-magic-numbers,readability-magic-numbers)
}// namespace dacoexec::test
#endif
