// Binary stdin/stdout filter driven by the pinned Go reference on Linux.
#include <cstddef>
#include <dacoexec/snappy.hpp>
#include <exception>
#include <iostream>
#include <iterator>
#include <span>
#include <string_view>
#include <vector>

auto main(int argc, char **argv) -> int
try {
  if (argc != 2) { return 1; }
  auto const mode = std::string_view(std::span(argv, 2).back());
  std::vector<char> const input(std::istreambuf_iterator<char>{ std::cin }, std::istreambuf_iterator<char>{});
  auto const bytes = std::as_bytes(std::span(input));
  if (mode == "frame") {
    static_cast<void>(dacoexec::snappy::compress_stream(bytes, std::cout));
  } else if (mode == "unframe") {
    static_cast<void>(dacoexec::snappy::decompress_stream(bytes, std::cout));
  } else {
    if (mode != "encode" && mode != "decode") { return 1; }
    auto const result =
      mode == "encode" ? dacoexec::snappy::compress_block(bytes) : dacoexec::snappy::decompress_block(bytes);
    for (auto byte : result) { std::cout.put(std::to_integer<char>(byte)); }
  }
  return std::cout ? 0 : 1;
} catch (std::exception const &error) {
  std::cerr << error.what() << '\n';
  return 1;
}
