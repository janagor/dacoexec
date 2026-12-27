#ifndef DACOEXEC_TEST_XZ_CASES_HPP
#define DACOEXEC_TEST_XZ_CASES_HPP
#include <dacoexec/xz/decoder.hpp>

namespace dacoexec::test {
// NOLINTBEGIN(cppcoreguidelines-avoid-magic-numbers,readability-magic-numbers) Fixture offsets and mutation exits.
inline auto xz_fixture() noexcept -> std::array<std::byte, 60>
{
  // Python liblzma. Block header at 12, stored LZMA2 at 24, padding at
  // 31, CRC64 at 32, index at 40 and stream footer at 48.
  // clang-format off
  constexpr std::array<unsigned char,60> data{
    0xfd,0x37,0x7a,0x58,0x5a,0x00,0x00,0x04,0xe6,0xd6,0xb4,0x46,
    0x02,0x00,0x21,0x01,0x00,0x00,0x00,0x00,0x37,0x27,0x97,0xd6,
    0x01,0x00,0x02,0x61,0x62,0x63,0x00,0x00,0x27,0x76,0x27,0x1a,
    0x4a,0x09,0xd8,0x2c,0x00,0x01,0x1b,0x03,0x0b,0x2f,0xb9,0x10,
    0x1f,0xb6,0xf3,0x7d,0x01,0x00,0x00,0x00,0x00,0x04,0x59,0x5a,
  };
  // clang-format on
  std::array<std::byte, data.size()> file{};
  std::ranges::copy(std::as_bytes(std::span(data)), file.begin());
  return file;
}

inline auto xz_checks() noexcept -> int
{
  constexpr xz::limits limits{ .max_output_bytes_ = 3, .max_records_ = 1, .max_dictionary_bytes_ = 4096 };
  xz::decoder stream;
  std::array<std::byte, xz::decoder::workspace_size(limits) + 1> storage{};
  auto const scratch = std::span(storage).subspan(1);
  std::array<std::byte, 3> output{};
  auto file = xz_fixture();
  if (stream.reset(limits, scratch.subspan(1)).has_value() || !stream.reset(limits, scratch).has_value()
      || !stream.cancel().has_value() || stream.step(file, true, output, 1).has_value()) {
    return 120;
  }
  file.at(32) ^= std::byte{ 1 };
  if (!stream.reset(limits, scratch).has_value()) { return 120; }
  auto const invalid = stream.step(file, true, output, 256);
  if (invalid.error_if() == nullptr || invalid.error_if()->field_ != field::checksum || stream.progress().complete_) {
    return 121;
  }
  file.at(32) ^= std::byte{ 1 };
  for (auto value : { std::byte{ 0xce }, std::byte{ 0x12 } }) {
    storage.fill(value);
    if (!stream.reset(limits, scratch).has_value()) { return 120; }
    auto const step = stream.step(file, true, output, 256);
    if (!step.has_value() || *step.value_if() != step_status::done || stream.progress().frames_ != 1
        || stream.progress().input_bytes_ != file.size() || stream.progress().delivered_bytes_ != output.size()
        || stream.progress().verified_bytes_ != output.size()) {
      return 122;
    }
    constexpr std::array pattern{ 'a', 'b', 'c' };
    for (std::size_t i = 0; i < output.size(); ++i) {
      if (output.at(i) != static_cast<std::byte>(pattern.at(i % pattern.size()))) { return 122; }
    }
  }
  return 0;
}

// NOLINTEND(cppcoreguidelines-avoid-magic-numbers,readability-magic-numbers)
}// namespace dacoexec::test
#endif
