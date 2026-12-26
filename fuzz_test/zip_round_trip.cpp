#include "../test/support/zip_schedules.hpp"
#include <cstddef>
#include <cstdlib>
#include <dacoexec/zip.hpp>
#include <span>
#include <vector>

extern "C" auto LLVMFuzzerTestOneInput(unsigned char const *data, std::size_t size) -> int
{
  using namespace dacoexec;
  auto const input = std::as_bytes(std::span(data, size));
  if (size > 4096) { return 0; }
  std::vector<std::byte> wire;
  auto sink = [&](std::span<std::byte const> bytes) {
    wire.insert(wire.end(), bytes.begin(), bytes.end());
    return write_result{ bytes.size() };
  };
  zip::writer<decltype(sink)> writer(sink, { .zip64_ = size % 2 != 0 });
  auto const checksum = detail::support::crc32(input);
  for (auto method : { zip::method::store, zip::method::deflate }) {
    auto page = input;
    auto source = [&](std::span<std::byte> output) {
      auto const read = archive::memory_source{ page }(0, output);
      page = page.subspan(read.count_);
      return read;
    };
    if (!writer.add("entry", source, method).has_value()) { std::abort(); }
  }
  if (!writer.finish().has_value()) { std::abort(); }
  auto const seen = test::observe_zip(wire, 8, 42);
  if (seen.error_ || seen.entries_ != 2 || seen.bytes_ != size * 2
      || seen.hash_ != detail::support::extend_crc32(checksum, input)) {
    std::abort();
  }
  return 0;
}
