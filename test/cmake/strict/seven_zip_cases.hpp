#ifndef DACOEXEC_TEST_SEVEN_ZIP_CASES_HPP
#define DACOEXEC_TEST_SEVEN_ZIP_CASES_HPP
#include <dacoexec/seven_zip_decoder.hpp>

namespace dacoexec::test {
static_assert(seven_zip::decoder_revision == 1);

// NOLINTBEGIN(cppcoreguidelines-avoid-magic-numbers,readability-magic-numbers) Fixture offsets and mutation exits.
inline auto seven_zip_fixture() noexcept -> std::array<std::byte, 71>
{
  // clang-format off
  constexpr std::array<unsigned char,71> data{
    0x37,0x7a,0xbc,0xaf,0x27,0x1c,0,4,0xe8,0x9f,0x1e,0xea, // Signature, version and start CRC
    3,0,0,0,0,0,0,0,36,0,0,0,0,0,0,0,0x10,0xfa,9,0xd2, // Next header follows three bytes
    'a','b','c',1,4,6,0,1,9,3,0, // Raw content, Header, MainStreams, PackInfo
    7,11,1,0,1,1,0,12,3,10,1,0xc2,0x41,0x24,0x35,0,0, // Copy folder, three bytes, CRC32
    5,1,17,5,0,'a',0,0,0,0,0 // One file named "a" in UTF-16LE
  };
  // clang-format on
  std::array<std::byte, data.size()> file{};
  std::ranges::copy(std::as_bytes(std::span(data)), file.begin());
  return file;
}

inline auto seven_zip_checks() noexcept -> int
{
  auto file = seven_zip_fixture();
  archive::memory_source const source{ file };
  seven_zip::index index;
  seven_zip::decoder reader;
  constexpr seven_zip::limits limits{
    .max_header_bytes_ = 36, .max_expanded_header_bytes_ = 0, .max_dictionary_bytes_ = 0
  };
  std::array<std::byte, seven_zip::index::workspace_size(limits) + 1> storage{};
  auto const scratch = std::span(storage).subspan(1);
  if (index.reset(file.size(), limits, scratch.subspan(1)).has_value()
      || !index.reset(file.size(), limits, scratch).has_value()) {
    return 123;
  }
  file.at(65) ^= std::byte{ 1 };
  auto const damaged = index.step(source, 512);
  if (damaged.error_if() == nullptr || damaged.error_if()->code_ != errc::checksum_mismatch || index.progress() != 0) {
    return 124;
  }
  file.at(65) ^= std::byte{ 1 };
  std::array<std::byte, 3> output{};
  for (auto value : { std::byte{ 0xce }, std::byte{ 0x12 } }) {
    storage.fill(value);
    output.fill(value);
    if (!index.reset(file.size(), limits, scratch).has_value()) { return 123; }
    auto const first = index.step(source, 512);
    if (!first.has_value() || *first.value_if() != seven_zip::index_status::entry) { return 125; }
    if (!reader.reset(index.current(), limits, {}).has_value() || !reader.cancel().has_value()
        || reader.step(source, output, 1).has_value() || !reader.reset(index.current(), limits, {}).has_value()) {
      return 123;
    }
    auto const end = index.step(source, 512);
    if (!end.has_value() || *end.value_if() != seven_zip::index_status::done) { return 125; }
    auto const step = reader.step(source, output, 512);
    if (!step.has_value() || *step.value_if() != step_status::done || reader.progress().frames_ != 1
        || !reader.metadata().verified_ || reader.progress().verified_bytes_ != 3 || reader.progress().input_bytes_ != 3
        || !std::ranges::equal(output, std::span(file).subspan(32, 3))) {
      return 125;
    }
  }
  return 0;
}

// NOLINTEND(cppcoreguidelines-avoid-magic-numbers,readability-magic-numbers)
}// namespace dacoexec::test
#endif
