#include <cstddef>
#include <cstdint>
#include <dacoexec/bit.hpp>
#include <dacoexec/integer.hpp>
#include <exception>
#include <iomanip>
#include <iostream>
#include <iterator>
#include <vector>

// One record per line. Report the exact bit length as well as padded bytes.
auto main() -> int
try {
  namespace codes = dacoexec::integer;
  constexpr unsigned bits = 8;
  std::uint64_t value = 0;
  std::int64_t signed_value = 0;
  unsigned order = 0;
  std::vector<std::byte> bytes;
  while (std::cin >> value >> signed_value >> order) {
    bytes.clear();
    auto const positive = value == 0 ? 1 : value;
    dacoexec::bit_writer writer(std::back_inserter(bytes));
    codes::write_varint(writer, value);
    codes::write_sleb128(writer, signed_value);
    codes::write_zigzag_uleb128(writer, signed_value);
    codes::write_fibonacci(writer, positive);
    codes::write_omega(writer, positive);
    codes::write_exp_golomb(writer, value, order);
    auto const padding = writer.finish();
    auto const length = (bytes.size() * bits) - padding;
    auto const matches = [](auto status, auto expected) -> bool {
      return status.has_value() && *status.value_if() == expected;
    };
    dacoexec::bit_reader reader;
    if (!reader.reset(bytes, length).has_value() || !matches(codes::read_uleb128(reader), value)
        || !matches(codes::read_sleb128(reader), signed_value)
        || !matches(codes::read_zigzag_uleb128(reader), signed_value)
        || !matches(codes::read_fibonacci(reader), positive) || !matches(codes::read_omega(reader), positive)
        || !matches(codes::read_exp_golomb(reader, order), value) || reader.remaining_bits() != 0) {
      return 1;
    }
    std::cout << std::dec << length << ' ' << std::hex << std::setfill('0');
    for (auto byte : bytes) { std::cout << std::setw(2) << std::to_integer<unsigned>(byte); }
    std::cout << '\n';
  }
  return std::cin.eof() && std::cout ? 0 : 1;
} catch (std::exception const &error) {
  std::cerr << error.what() << '\n';
  return 1;
}
