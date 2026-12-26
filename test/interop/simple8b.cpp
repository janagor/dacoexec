// The Go driver supplies decimal values followed by numeric EncodeAll words.
#include <cstddef>
#include <cstdint>
#include <dacoexec/detail/packing/simple8b.hpp>
#include <exception>
#include <iostream>
#include <span>
#include <vector>

auto main() -> int
try {
  std::size_t records = 0;
  std::size_t count{};
  while (std::cin >> count) {
    constexpr std::size_t limit = 4096;
    if (count > limit) { return 1; }
    std::vector<std::uint64_t> values(count);
    for (auto &value : values) { std::cin >> value; }
    std::size_t groups{};
    if (!(std::cin >> groups) || groups > count) { return 1; }
    std::span<std::uint64_t const> remaining(values);
    for (std::size_t index = 0; index < groups; ++index) {
      std::uint64_t word{};
      auto const actual = dacoexec::detail::packing::next_group(remaining);
      if (!(std::cin >> word) || !actual.has_value() || *actual.value_if() != word) { return 1; }
    }
    if (!remaining.empty()) { return 1; }
    ++records;
  }
  std::cout << records << " Simple-8b records matched\n";
  return std::cin.eof() && records != 0 ? 0 : 1;
} catch (std::exception const &error) {
  std::cerr << error.what() << '\n';
  return 1;
}
