// Exercise the ZIP32 count boundary without relying on command-line length.
#include <cstddef>
#include <cstdint>
#include <dacoexec/zip.hpp>
#include <fstream>
#include <limits>
#include <span>
#include <string>

auto main(int argc, char **argv) -> int
{
  using namespace dacoexec;
  if (argc != 2) { return 1; }
  std::ofstream file(std::span(argv, 2).back(), std::ios::binary);
  auto sink = [&file](std::span<std::byte const> data) -> write_result {
    file.write(reinterpret_cast<char const *>(data.data()), static_cast<std::streamsize>(data.size()));
    return { .accepted_ = file ? data.size() : 0U, .failed_ = !file };
  };
  auto empty = [](std::span<std::byte>) -> read_result { return { .final_ = true }; };
  zip::writer<decltype(sink)> writer(sink);
  constexpr auto maximum = std::numeric_limits<std::uint16_t>::max();
  for (unsigned index = 0; index < maximum; ++index) {
    auto const added = writer.add(std::to_string(index), empty, zip::method::store);
    if (!added.has_value() || added.value_if()->status_ != encode_status::complete) { return 2; }
  }
  auto const finished = writer.finish();
  file.close();
  return file && finished.has_value() && finished.value_if()->status_ == encode_status::complete ? 0 : 3;
}
