#ifndef DACOEXEC_TEST_FLAC_CASES_HPP
#define DACOEXEC_TEST_FLAC_CASES_HPP
#include <dacoexec/flac/decoder.hpp>

namespace dacoexec::test {
static_assert(flac::decoder_revision == 1);

// NOLINTBEGIN(cppcoreguidelines-avoid-magic-numbers,readability-magic-numbers) Fixture offsets and mutation exits.
inline auto flac_fixture() noexcept -> std::array<std::byte, 57>
{
  // libFLAC 1.5.0 silence seed, vendor block removed and STREAMINFO marked last.
  // 44100 Hz, 16 stereo sample frames of signed 16-bit zeroes.
  constexpr std::array<unsigned char, 57> data{ 0x66,
    0x4c,
    0x61,
    0x43,
    0x80,
    0,
    0,
    0x22,
    0x10,
    0,
    0x10,
    0,
    0,
    0,
    15,
    0,
    0,
    15,
    0x0a,
    0xc4,
    0x42,
    0xf0,
    0,
    0,
    0,
    16,
    0x3b,
    0x5d,
    0x3c,
    0x7d,
    0x20,
    0x7e,
    0x37,
    0xdc,
    0xee,
    0xed,
    0xd3,
    0x01,
    0xe3,
    0x5e,
    0x2e,
    0x58,
    // Frame 0, 16 samples, CRC-8 92, two constant subframes, CRC-16 ac06.
    0xff,
    0xf8,
    0x69,
    0x18,
    0,
    15,
    0x92,
    0,
    0,
    0,
    0,
    0,
    0,
    0xac,
    0x06 };
  std::array<std::byte, data.size()> file{};
  std::ranges::copy(std::as_bytes(std::span(data)), file.begin());
  return file;
}

inline auto flac_checks() noexcept -> int
{
  constexpr flac::limits limits{ .max_output_bytes_ = 64, .max_block_size_ = 16, .max_channels_ = 2 };
  flac::decoder stream;
  std::array<std::byte, flac::decoder::workspace_size(limits) + 1> storage{};
  auto const scratch = std::span(storage).subspan(1);
  std::array<std::byte, 64> output{};
  auto file = flac_fixture();
  if (stream.reset(limits, scratch.subspan(1)).has_value() || !stream.reset(limits, scratch).has_value()
      || !stream.cancel().has_value() || stream.step(file, true, output, 1).has_value()) {
    return 123;
  }
  if (!stream.reset(limits, scratch).has_value()) { return 123; }
  file.back() ^= std::byte{ 1 };
  auto const invalid = stream.step(file, true, output, 4096);
  if (invalid.error_if() == nullptr || invalid.error_if()->code_ != errc::checksum_mismatch
      || stream.progress().complete_ || stream.progress().delivered_bytes_ != 0 || stream.md5_verified()) {
    return 124;
  }
  file.back() ^= std::byte{ 1 };
  for (auto value : { std::byte{ 0xce }, std::byte{ 0x12 } }) {
    storage.fill(value);
    output.fill(value);
    if (!stream.reset(limits, scratch).has_value() || stream.md5_verified()) { return 123; }
    auto const step = stream.step(file, true, output, 4096);
    if (!step.has_value() || *step.value_if() != step_status::done || stream.progress().frames_ != 1
        || stream.progress().input_bytes_ != file.size() || stream.progress().delivered_bytes_ != output.size()
        || stream.progress().verified_bytes_ != output.size() || !stream.md5_verified() || stream.sample_frames() != 16
        || !std::ranges::all_of(output, [](std::byte byte) -> bool { return byte == std::byte{}; })) {
      return 125;
    }
  }
  return 0;
}

// NOLINTEND(cppcoreguidelines-avoid-magic-numbers,readability-magic-numbers)
}// namespace dacoexec::test
#endif
