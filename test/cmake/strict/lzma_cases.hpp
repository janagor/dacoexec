#ifndef DACOEXEC_TEST_LZMA_CASES_HPP
#define DACOEXEC_TEST_LZMA_CASES_HPP
#include <dacoexec/lzma/decoder.hpp>

namespace dacoexec::test {
// NOLINTBEGIN(cppcoreguidelines-avoid-magic-numbers,readability-magic-numbers) Fixture offsets and mutation exits.
inline auto lzma_fixture() noexcept -> std::array<std::byte, 31>
{
  // Python liblzma, FORMAT_ALONE. lc=3 lp=0 pb=2, 4 KiB dictionary,
  // unknown size, four literals then overlapping matches at distance four.
  // clang-format off
  constexpr std::array<unsigned char,31> data{
    0x5d,0,0x10,0,0,0xff,0xff,0xff,0xff,0xff,0xff,0xff,0xff,
    0,0x20,0x90,0x84,0x76,0xc9,0x74,0x0b,0x9a,0x3d,0xe1,0x07,0xff,0xff,0xfa,0x4b,0x80,0};
  // clang-format on
  std::array<std::byte, data.size()> file{};
  std::ranges::copy(std::as_bytes(std::span(data)), file.begin());
  return file;
}

inline auto lzma_checks() noexcept -> int
{
  constexpr lzma::limits limits{ .max_output_bytes_ = 520, .max_dictionary_bytes_ = 4096, .max_context_bits_ = 3 };
  lzma::decoder stream;
  std::array<std::byte, lzma::decoder::workspace_size(limits) + 1> storage{};
  auto const scratch = std::span(storage).subspan(1);
  std::array<std::byte, 520> output{};
  auto file = lzma_fixture();
  if (stream.reset(limits, scratch.subspan(1)).has_value() || !stream.reset(limits, scratch).has_value()
      || !stream.cancel().has_value() || stream.step(file, true, output, 1).has_value()) {
    return 114;
  }
  file.back() ^= std::byte{ 1 };
  if (!stream.reset(limits, scratch).has_value()) { return 114; }
  auto const invalid = stream.step(file, true, output, 256);
  if (invalid.error_if() == nullptr || invalid.error_if()->field_ != field::end_of_stream
      || stream.progress().complete_) {
    return 115;
  }
  file.back() ^= std::byte{ 1 };
  for (auto value : { std::byte{ 0xce }, std::byte{ 0x12 } }) {
    storage.fill(value);
    if (!stream.reset(limits, scratch).has_value()) { return 114; }
    auto const step = stream.step(file, true, output, 256);
    if (!step.has_value() || *step.value_if() != step_status::done || stream.progress().frames_ != 1
        || stream.progress().input_bytes_ != file.size() || stream.progress().delivered_bytes_ != output.size()
        || stream.progress().verified_bytes_ != 0) {
      return 116;
    }
    for (std::size_t i = 0; i < output.size(); ++i) {
      if (output.at(i) != static_cast<std::byte>('A' + (i % 4))) { return 116; }
    }
  }
  return 0;
}

// NOLINTEND(cppcoreguidelines-avoid-magic-numbers,readability-magic-numbers)
}// namespace dacoexec::test
#endif
