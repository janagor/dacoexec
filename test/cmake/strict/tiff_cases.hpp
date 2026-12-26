#ifndef DACOEXEC_TEST_TIFF_CASES_HPP
#define DACOEXEC_TEST_TIFF_CASES_HPP
#include <dacoexec/tiff_decoder.hpp>

namespace dacoexec::test {
static_assert(tiff::decoder_revision == 1);

// NOLINTBEGIN(cppcoreguidelines-avoid-magic-numbers,readability-magic-numbers) Fixture offsets and mutation exits.
inline auto tiff_fixture() noexcept -> std::array<std::byte, 99>
{
  // Classic little-endian 1 x 1 grayscale. Each IFD field holds a single inline SHORT.
  // clang-format off
  constexpr std::array<unsigned char, 99> data{
    'I','I',42,0,8,0,0,0,7,0,
    0,1,3,0,1,0,0,0,1,0,0,0, // ImageWidth
    1,1,3,0,1,0,0,0,1,0,0,0, // ImageLength
    2,1,3,0,1,0,0,0,8,0,0,0, // BitsPerSample
    3,1,3,0,1,0,0,0,1,0,0,0, // Compression
    6,1,3,0,1,0,0,0,1,0,0,0, // PhotometricInterpretation
    17,1,3,0,1,0,0,0,98,0,0,0, // StripOffsets
    23,1,3,0,1,0,0,0,1,0,0,0, // StripByteCounts
    0,0,0,0,0x7f // No following IFD, then one raw sample.
  };
  // clang-format on
  std::array<std::byte, data.size()> file{};
  std::ranges::copy(std::as_bytes(std::span(data)), file.begin());
  return file;
}

inline auto tiff_checks() noexcept -> int
{
  auto file = tiff_fixture();
  archive::memory_source const source{ file };
  tiff::index index;
  file.at(18) = std::byte{ 2 };
  if (!index.reset(file.size()).has_value()) { return 124; }
  auto const invalid = index.step(source, 512);
  if (invalid.error_if() == nullptr || invalid.error_if()->field_ != field::payload_size) { return 124; }
  file.at(18) = std::byte{ 1 };
  if (!index.reset(file.size()).has_value()) { return 123; }
  auto const found = index.step(source, 512);
  if (!found.has_value() || *found.value_if() != tiff::index_status::page || index.current().workspace_size() != 2) {
    return 123;
  }
  tiff::decoder stream;
  std::array<std::byte, 3> storage{};
  auto const scratch = std::span(storage).subspan(1);
  std::array<std::byte, 1> output{};
  if (stream.reset(index.current(), {}, scratch.subspan(1)).has_value()
      || !stream.reset(index.current(), {}, scratch).has_value() || !stream.cancel().has_value()
      || stream.step(source, output, 1).has_value()) {
    return 123;
  }
  for (auto value : { std::byte{ 0xce }, std::byte{ 0x12 } }) {
    storage.fill(value);
    output.fill(value);
    if (!stream.reset(index.current(), {}, scratch).has_value()) { return 123; }
    auto const step = stream.step(source, output, 512);
    if (!step.has_value() || *step.value_if() != step_status::done || stream.progress().frames_ != 1
        || stream.progress().input_bytes_ != 1 || stream.progress().delivered_bytes_ != 1
        || output.front() != file.back()) {
      return 125;
    }
  }
  return 0;
}

// NOLINTEND(cppcoreguidelines-avoid-magic-numbers,readability-magic-numbers)
}// namespace dacoexec::test
#endif
