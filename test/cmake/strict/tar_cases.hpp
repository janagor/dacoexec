#ifndef DACOEXEC_TEST_TAR_CASES_HPP
#define DACOEXEC_TEST_TAR_CASES_HPP
#include <dacoexec/tar_decoder.hpp>

namespace dacoexec::test {
// NOLINTBEGIN(cppcoreguidelines-avoid-magic-numbers,readability-magic-numbers) Wire offsets and mutation exits.
// Python tarfile.USTAR_FORMAT, TarInfo("file") with size 3. Checksum 06600.
inline auto tar_fixture() noexcept -> std::array<std::byte, 2048>
{
  std::array<std::byte, 2048> file{};
  auto const insert = [&](std::size_t offset, std::string_view text) -> void {
    std::ranges::copy(std::as_bytes(std::span(text)), std::span(file).subspan(offset).begin());
  };
  insert(0, "file");
  insert(100, "0000644");
  insert(108, "0000000");
  insert(116, "0000000");
  insert(124, "00000000003");
  insert(136, "00000000000");
  insert(148, "006600");
  insert(155, " 0");
  insert(257, "ustar");
  insert(263, "00");
  insert(512, "abc");
  return file;
}

inline auto tar_checks() noexcept -> int
{
  auto file = tar_fixture();
  tar::decoder parser;
  std::array<std::byte, 3> output{};
  if (!parser.reset({}, 0).has_value() || !parser.cancel().has_value()
      || parser.step(file, true, output, 1).has_value()) {
    return 93;
  }
  if (!parser.reset({ .max_output_bytes_ = 2 }, 0).has_value() || parser.step(file, true, output, 8).has_value()) {
    return 94;
  }
  file.front() = std::byte{ 'X' };
  if (!parser.reset({}, 0).has_value()) { return 94; }
  auto const bad = parser.step(file, true, output, 8);
  if (bad.error_if() == nullptr || bad.error_if()->code_ != errc::checksum_mismatch) { return 95; }
  file.front() = std::byte{ 'f' };
  for (bool const complete : { false, true }) {
    if (!parser.reset({ .max_output_bytes_ = 3 }, 0).has_value()) { return 94; }
    auto input = std::span(file).first(complete ? 2048U : 1536U);
    auto const entry = parser.step(input, true, output, 8);
    if (!entry.has_value() || *entry.value_if() != tar::status::entry || parser.current().size_ != 3) { return 96; }
    output.fill(std::byte{ 0xac });
    auto const result = parser.step(input.subspan(512), true, output, 8);
    if (!complete) {
      if (result.has_value() || parser.progress().verified_bytes_ != 0) { return 97; }
    } else if (!result.has_value() || *result.value_if() != tar::status::done || output.front() != std::byte{ 'a' }
               || output.back() != std::byte{ 'c' } || parser.progress().verified_bytes_ != 3) {
      return 98;
    }
  }
  std::array<std::byte, 512> zeros{};
  if (!parser.reset().has_value()) { return 99; }
  for (int i = 0; i < 4096; ++i) {
    auto const step = parser.step(zeros, false, {}, 1);
    if (!step.has_value() || parser.progress().consumed_ != 512) { return 100; }
  }
  if (!parser.step({}, true, {}, 1).has_value() || !parser.progress().complete_) { return 101; }
  return 0;
}

// bz2.compress(tar_fixture()) including an independently generated combined CRC.
inline auto compressed_tar_checks(std::span<std::byte> scratch) noexcept -> bool
{
  // clang-format off
  std::array<unsigned char,94> wire{
    66,90,104,57,49,65,89,38,83,89,163,92,107,169,0,0,46,91,
    128,201,128,64,0,77,0,0,4,123,36,30,0,8,8,32,0,84,
    80,100,0,3,79,80,73,18,100,30,166,64,50,90,133,176,140,134,
    100,4,188,140,200,218,116,16,192,208,233,62,238,34,178,67,215,89,
    132,76,80,246,182,135,212,48,3,214,191,139,185,34,156,40,72,81,
    174,53,212,128};
  // clang-format on
  tar::bzip2_decoder reader;
  std::array<std::byte, 3> output{};
  if (reader.reset({}, 0, scratch.first(scratch.size() - 1)).has_value()) { return false; }
  for (bool const damage : { false, true, false }) {
    std::ranges::fill(scratch, std::byte{ 0xab });
    if (!reader.reset({}, 0, scratch).has_value()) { return false; }
    wire.at(91) = damage ? 52 : 53;
    std::span<std::byte const> input = std::as_bytes(std::span(wire));
    auto page = std::span<std::byte>(output);
    for (;;) {
      auto const status = reader.step(input, true, page, 1);
      auto const progress = reader.progress();
      if (!status.has_value()) {
        if (!damage || progress.verified_bytes_ != 0 || progress.delivered_bytes_ != 3) { return false; }
        break;
      }
      input = input.subspan(progress.consumed_);
      page = page.subspan(progress.written_);
      if (*status.value_if() == tar::status::done) {
        if (damage || !page.empty() || !input.empty() || progress.verified_bytes_ != 3) { return false; }
        break;
      }
    }
  }
  return true;
}

// NOLINTEND(cppcoreguidelines-avoid-magic-numbers,readability-magic-numbers)
}// namespace dacoexec::test
#endif
