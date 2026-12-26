#ifndef DACOEXEC_TEST_LZMA2_CASES_HPP
#define DACOEXEC_TEST_LZMA2_CASES_HPP
#include <dacoexec/lzma2_decoder.hpp>

namespace dacoexec::test {
// NOLINTBEGIN(cppcoreguidelines-avoid-magic-numbers,readability-magic-numbers) Fixture offsets and mutation exits.
inline auto lzma2_fixture() noexcept -> std::array<std::byte, 24>
{
  // Python liblzma. E0 resets everything. Sizes 03e7 and 0010 encode
  // 1000 plain bytes and 17 packed bytes. 5d selects lc=3 lp=0 pb=2.
  // clang-format off
  constexpr std::array<unsigned char,24> data{
    0xe0,0x03,0xe7,0x00,0x10,0x5d,0x00,0x24,0x19,0x49,0x98,0x6f,
    0xbf,0xf1,0x1b,0xff,0xef,0xff,0xa3,0x9d,0x4e,0xc8,0x00,0x00,
  };
  // clang-format on
  std::array<std::byte, data.size()> file{};
  std::ranges::copy(std::as_bytes(std::span(data)), file.begin());
  return file;
}

inline auto lzma2_checks() noexcept -> int
{
  constexpr lzma2::limits limits{ .max_output_bytes_ = 1000, .dictionary_size_ = 4096 };
  lzma2::decoder stream;
  std::array<std::byte, lzma2::decoder::workspace_size(limits) + 1> storage{};
  auto const scratch = std::span(storage).subspan(1);
  std::array<std::byte, 1000> output{};
  auto file = lzma2_fixture();
  if (stream.reset(limits, scratch.subspan(1)).has_value() || !stream.reset(limits, scratch).has_value()
      || !stream.cancel().has_value() || stream.step(file, true, output, 1).has_value()) {
    return 117;
  }
  file.at(file.size() - 2) ^= std::byte{ 1 };
  if (!stream.reset(limits, scratch).has_value()) { return 117; }
  auto const invalid = stream.step(file, true, output, 256);
  if (invalid.error_if() == nullptr || invalid.error_if()->field_ != field::entropy_state
      || stream.progress().complete_) {
    return 118;
  }
  file.at(file.size() - 2) ^= std::byte{ 1 };
  for (auto value : { std::byte{ 0xce }, std::byte{ 0x12 } }) {
    storage.fill(value);
    if (!stream.reset(limits, scratch).has_value()) { return 117; }
    auto const step = stream.step(file, true, output, 256);
    if (!step.has_value() || *step.value_if() != step_status::done || stream.progress().frames_ != 1
        || stream.progress().input_bytes_ != file.size() || stream.progress().delivered_bytes_ != output.size()
        || stream.progress().verified_bytes_ != 0) {
      return 119;
    }
    constexpr std::array pattern{ 'H', 'e', 'l', 'l', 'o' };
    for (std::size_t i = 0; i < output.size(); ++i) {
      if (output.at(i) != static_cast<std::byte>(pattern.at(i % pattern.size()))) { return 119; }
    }
  }
  return 0;
}

// NOLINTEND(cppcoreguidelines-avoid-magic-numbers,readability-magic-numbers)
}// namespace dacoexec::test
#endif
