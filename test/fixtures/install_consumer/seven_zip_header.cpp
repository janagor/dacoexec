#include <array>
#include <cstddef>
#include <cstdint>
#include <dacoexec/archive.hpp>
#include <dacoexec/decoder.hpp>
#include <dacoexec/encoder.hpp>
#include <dacoexec/seven_zip.hpp>
#include <span>
#include <vector>

[[nodiscard]] auto installed_seven_zip_round_trip() -> bool
{
  namespace archive = dacoexec::seven_zip;
  std::array const data{ std::byte{ 'a' }, std::byte{ 'b' }, std::byte{ 'c' } };
  std::array const files{ archive::file{ .name_ = "entry", .data_ = data, .method_ = archive::method::lzma2 } };
  std::vector<std::byte> file;
  auto sink = [&](std::span<std::byte const> bytes) -> dacoexec::write_result {
    file.insert(file.end(), bytes.begin(), bytes.end());
    return { .accepted_ = bytes.size() };
  };
  constexpr std::uint32_t dictionary = 4096;
  auto const encoded = archive::encode(files, sink, { .properties_ = { .dictionary_size_ = dictionary } });
  if (!encoded.has_value() || encoded.value_if()->status_ != dacoexec::encode_status::complete) { return false; }
  archive::limits const limits{ .max_dictionary_bytes_ = dictionary };
  std::vector<std::byte> scratch(archive::index::workspace_size(limits));
  dacoexec::archive::memory_source const source{ file };
  archive::index index;
  if (!index.reset(file.size(), limits, scratch).has_value()) { return false; }
  auto const found = index.step(source, 512);
  if (!found.has_value() || *found.value_if() != archive::index_status::entry) { return false; }
  archive::decoder stream;
  std::vector<std::byte> memory(index.current().workspace_size());
  if (!stream.reset(index.current(), limits, memory).has_value()) { return false; }
  auto const end = index.step(source, 512);
  if (!end.has_value() || *end.value_if() != archive::index_status::done) { return false; }
  std::array<std::byte, 3> output{};
  auto const result = stream.step(source, output, 512);
  return result.has_value() && *result.value_if() == dacoexec::step_status::done && stream.metadata().verified_
         && output == data;
}
