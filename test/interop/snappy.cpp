#include "../support/encode_cases.hpp"
#include "../support/lz_cases.hpp"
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
    static_cast<void>(dacoexec::test::encode_checked(bytes, std::cout, dacoexec::snappy::encode_options{}));
  } else if (mode == "unframe") {
    if (!dacoexec::test::read_lz<dacoexec::snappy::decoder>(bytes, std::cout).has_value()) { return 1; }
  } else {
    if (mode != "encode" && mode != "decode") { return 1; }
    auto const result = mode == "encode" ? dacoexec::test::encode_bytes<dacoexec::snappy::block_encode_options>(bytes)
                                         : dacoexec::test::valid_lz<dacoexec::snappy::block_decoder>(bytes);
    for (auto byte : result) { std::cout.put(std::to_integer<char>(byte)); }
  }
  return std::cout ? 0 : 1;
} catch (std::exception const &error) {
  std::cerr << error.what() << '\n';
  return 1;
}
