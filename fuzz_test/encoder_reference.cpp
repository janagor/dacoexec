// Host-only transport for checking the exact wire produced by the fuzz schedules.
#include "encode_schedules.hpp"
#include <array>
#include <cstddef>
#include <cstdio>
#include <dacoexec/deflate.hpp>
#include <dacoexec/gzip.hpp>
#include <dacoexec/zlib.hpp>
#include <span>
#include <string_view>
#include <vector>

auto main(int argc, char **argv) -> int
try {
  namespace fixture = dacoexec::test;
  if (argc != 3) { return 1; }
  auto const args = std::span(argv, 3).subspan(1);
  auto const codec = std::string_view(args.front());
  auto const mode = std::string_view(args.back());
  if (mode != "split" && mode != "full") { return 1; }
  auto const block_size = mode == "split" ? fixture::encode_split : fixture::encode_input_limit;
  std::array<std::byte, fixture::encode_input_limit + 1> bytes{};
  auto const count = std::fread(bytes.data(), 1, bytes.size(), stdin);
  if (count > fixture::encode_input_limit || std::ferror(stdin) != 0) { return 1; }
  auto const input = std::span(bytes).first(count);
  std::vector<std::byte> wire;
  if (codec == "deflate") {
    wire = fixture::encode_schedules(input, dacoexec::deflate::encode_options{ .block_size_ = block_size });
  } else if (codec == "zlib") {
    wire = fixture::encode_schedules(input, dacoexec::zlib::encode_options{ .block_size_ = block_size });
  } else if (codec == "gzip") {
    wire = fixture::encode_members(input, dacoexec::gzip::encode_options{ .block_size_ = block_size });
  } else {
    return 1;
  }
  return std::fwrite(wire.data(), 1, wire.size(), stdout) == wire.size() ? 0 : 1;
} catch (...) {
  return 1;
}
