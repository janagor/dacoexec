#ifndef DACOEXEC_TEST_ZSTD_CASES_HPP
#define DACOEXEC_TEST_ZSTD_CASES_HPP
#include <dacoexec/zstd/decoder.hpp>

namespace dacoexec::test {
// NOLINTBEGIN(cppcoreguidelines-avoid-magic-numbers,readability-magic-numbers) Fixture offsets and mutation exits.
inline auto zstd_fixture() noexcept -> std::array<std::byte, 25>
{
  // libzstd 1.5.7. 520-byte single-segment frame, four literals "ABCD",
  // one 516-byte match at distance four and checksum 0x5292a8d9.
  // clang-format off
  constexpr std::array<unsigned char, 25> data{
    0x28, 0xb5, 0x2f, 0xfd, 0x64, 8, 1, 0x5d, 0, 0, 0x20, 'A', 'B', 'C', 'D',
    1, 0, 1, 0xae, 0x1c, 0x11, 0xd9, 0xa8, 0x92, 0x52 };
  // clang-format on
  std::array<std::byte, data.size()> file{};
  std::ranges::copy(std::as_bytes(std::span(data)), file.begin());
  return file;
}

inline auto zstd_checks() noexcept -> int
{
  using zstd::decoder;
  using zstd::limits;
  constexpr limits policy{ .max_window_bytes_ = 520 };
  std::array<std::byte, decoder::workspace_size(policy)> scratch{};
  std::array<std::byte, 520> output{};
  decoder stream;
  auto file = zstd_fixture();
  if (stream.reset(policy, std::span(scratch).subspan(1)).has_value() || !stream.reset(policy, scratch).has_value()
      || !stream.cancel().has_value() || stream.step(file, true, output, 1).has_value()) {
    return 109;
  }
  file.back() ^= std::byte{ 1 };
  if (!stream.reset(policy, scratch).has_value()) { return 110; }
  auto const damaged = stream.step(file, true, output, 256);
  if (damaged.error_if() == nullptr || damaged.error_if()->code_ != errc::checksum_mismatch
      || stream.progress().verified_bytes_ != 0) {
    return 111;
  }
  file.back() ^= std::byte{ 1 };
  for (auto count : { 1, 128 }) {
    scratch.fill(std::byte{ 0xce });
    if (!stream.reset(policy, scratch).has_value()) { return 110; }
    for (int i = 1; i <= count; ++i) {
      auto const status = stream.step(file, i == count, output, 256);
      if (!status.has_value() || *status.value_if() != (i == count ? step_status::done : step_status::need_input)
          || output.back() != std::byte{ 'D' }) {
        return 112;
      }
      if (stream.progress().verified_bytes_ != std::uint64_t{ 520 } * static_cast<unsigned>(i)) { return 113; }
    }
  }
  return 0;
}

// NOLINTEND(cppcoreguidelines-avoid-magic-numbers,readability-magic-numbers)
}// namespace dacoexec::test
#endif
