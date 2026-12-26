#ifndef DACOEXEC_TEST_QOI_CASES_HPP
#define DACOEXEC_TEST_QOI_CASES_HPP
#include <algorithm>
#include <array>
#include <cstddef>
#include <dacoexec/qoi_decoder.hpp>
#include <span>

namespace dacoexec::test {
// NOLINTBEGIN(cppcoreguidelines-avoid-magic-numbers,readability-magic-numbers) QOI vectors and mutation exits.
// RUN, RGB, DIFF, LUMA, RGBA, two repeats, a cache hit and transparent black.
inline auto qoi_fixture() noexcept -> std::array<std::byte, 38>
{
  // clang-format off
  constexpr std::array<unsigned char,38> data{
    'q','o','i','f', 0,0,0,9, 0,0,0,1, 4,0,
    0xc0, 0xfe,1,2,3, 0x7f, 0xa1,0x88, 0xff,16,32,48,64, 0xc1,0x35,0x00,
    0,0,0,0,0,0,0,1
  };
  // clang-format on
  std::array<std::byte, data.size()> file{};
  std::ranges::copy(std::as_bytes(std::span(data)), file.begin());
  return file;
}

inline auto qoi_checks() noexcept -> int
{
  auto file = qoi_fixture();
  qoi::decoder decoder;
  std::array<std::byte, 36> output{};
  if (!decoder.reset().has_value() || !decoder.cancel().has_value()
      || decoder.step(file, true, output, 1).has_value()) {
    return 67;
  }
  for (bool const damage : { true, false }) {
    if (!decoder.reset({ .max_output_bytes_ = output.size() + (damage ? 1U : 0U) }).has_value()) { return 68; }
    output.fill(std::byte{ 0xAC });
    if (damage) { file.back() = std::byte{}; }
    auto const status = decoder.step(file, true, output, 128);
    if (damage) {
      if (status.error_if() == nullptr || status.error_if()->code_ != errc::invalid_archive
          || decoder.progress().verified_bytes_ != 0) {
        return 87;
      }
      file.back() = std::byte{ 1 };
    } else {
      if (!status.has_value() || *status.value_if() != step_status::done || decoder.progress().verified_bytes_ != 36
          || decoder.progress().input_bytes_ != file.size()) {
        return 88;
      }
      if (output.at(3) != std::byte{ 255 } || output.at(16) != std::byte{ 16 } || output.at(31) != std::byte{ 255 }
          || output.back() != std::byte{ 0 }) {
        return 89;
      }
    }
  }
  // 128 full runs across row boundaries, using the same fixed decoder.
  file.at(7) = std::byte{ 62 };
  file.at(11) = std::byte{ 128 };
  if (!decoder.reset().has_value()
      || !decoder.step(std::span(file).first(qoi::header_bytes), false, {}, 4).has_value()) {
    return 67;
  }
  std::array const run{ std::byte{ 0xfd } };
  std::array<std::byte, std::size_t{ 62 } * 4> page{};
  for (unsigned index = 0; index < 128; ++index) {
    auto const step = decoder.step(run, false, page, 128);
    if (!step.has_value() || *step.value_if() != step_status::need_input
        || decoder.progress().written_ != page.size()) {
      return 68;
    }
  }
  auto const step = decoder.step(std::span(file).last(8), true, {}, 4);
  if (!step.has_value() || *step.value_if() != step_status::done
      || decoder.progress().verified_bytes_ != 128 * page.size()) {
    return 69;
  }
  return 0;
}

// NOLINTEND(cppcoreguidelines-avoid-magic-numbers,readability-magic-numbers)
}// namespace dacoexec::test
#endif
