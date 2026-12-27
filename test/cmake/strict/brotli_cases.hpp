#ifndef DACOEXEC_TEST_BROTLI_CASES_HPP
#define DACOEXEC_TEST_BROTLI_CASES_HPP
#include <dacoexec/brotli/decoder.hpp>

namespace dacoexec::test {
static_assert(brotli::decoder_revision == 1);

// NOLINTBEGIN(cppcoreguidelines-avoid-magic-numbers,readability-magic-numbers) Fixture offsets and mutation exits.
inline auto brotli_fixture() noexcept -> std::array<std::byte, 16>
{
  // Brotli 1.2.0, WBITS 10, final compressed meta-block, MLEN 1000.
  constexpr std::array<unsigned char, 16> data{
    0xa1, 0x38, 0x1f, 0xc0, 0x2f, 0x8d, 0x54, 0xc6, 0xf6, 0x26, 0x5a, 0x8b, 0x02, 0x3a, 0x63, 0x0d
  };
  std::array<std::byte, data.size()> file{};
  std::ranges::copy(std::as_bytes(std::span(data)), file.begin());
  return file;
}

inline auto brotli_checks() noexcept -> int
{
  constexpr brotli::limits limits{ .max_output_bytes_ = 1000, .max_window_bits_ = 10, .max_trees_ = 1 };
  brotli::decoder stream;
  std::array<std::byte, brotli::decoder::workspace_size(limits) + 1> storage{};
  auto const scratch = std::span(storage).subspan(1);
  std::array<std::byte, 1000> output{};
  auto file = brotli_fixture();
  if (stream.reset(limits, scratch.subspan(1)).has_value() || !stream.reset(limits, scratch).has_value()
      || !stream.cancel().has_value() || stream.step(file, true, output, 1).has_value()) {
    return 123;
  }
  if (!stream.reset(limits, scratch).has_value()) { return 123; }
  constexpr std::array padded{ std::byte{ 0xa1 }, std::byte{ 0x81 } };
  auto const invalid = stream.step(padded, true, output, 4096);
  if (invalid.error_if() == nullptr || invalid.error_if()->field_ != field::padding || stream.progress().complete_) {
    return 124;
  }
  for (auto value : { std::byte{ 0xce }, std::byte{ 0x12 } }) {
    storage.fill(value);
    if (!stream.reset(limits, scratch).has_value()) { return 123; }
    auto const step = stream.step(file, true, output, 4096);
    if (!step.has_value() || *step.value_if() != step_status::done || stream.progress().frames_ != 1
        || stream.progress().input_bytes_ != file.size() || stream.progress().delivered_bytes_ != output.size()
        || stream.progress().verified_bytes_ != 0) {
      return 125;
    }
    constexpr std::array pattern{ 'H', 'e', 'l', 'l', 'o' };
    for (std::size_t i = 0; i < output.size(); ++i) {
      if (output.at(i) != static_cast<std::byte>(pattern.at(i % pattern.size()))) { return 125; }
    }
  }
  return 0;
}

// NOLINTEND(cppcoreguidelines-avoid-magic-numbers,readability-magic-numbers)
}// namespace dacoexec::test
#endif
