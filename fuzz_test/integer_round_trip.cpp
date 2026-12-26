#include <array>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <dacoexec/bit.hpp>
#include <dacoexec/integer.hpp>
#include <span>

// NOLINTNEXTLINE(readability-identifier-naming) Entry point required by libFuzzer.
extern "C" auto LLVMFuzzerTestOneInput(std::uint8_t const *data, std::size_t size) -> int
{
  namespace codes = dacoexec::integer;
  constexpr std::size_t limit = 4096;
  constexpr unsigned bits = 8;
  constexpr unsigned orders = 64;
  constexpr std::size_t max_values = limit / sizeof(std::uint64_t);
  if (size == 0 || size > limit) { return 0; }
  std::span input(data, size);
  for (std::size_t i = 0; i < max_values && !input.empty(); ++i) {
    auto const order = input.front() % orders;
    auto const offset = input.back() % bits;
    std::uint64_t value = 0;
    for (unsigned j = 0; j < sizeof(value) && !input.empty(); ++j) {
      value = (value << bits) | input.front();
      input = input.subspan(1);
    }
    auto const positive = value == 0 ? 1 : value;
    auto const signed_value = std::bit_cast<std::int64_t>(value);
    // 7 offset + 3*80 LEB + 93 Fibonacci + 76 omega + 129 Exp-Golomb.
    constexpr std::size_t capacity = 72;
    std::array<std::byte, capacity> buffer{};
    dacoexec::bit_writer writer(buffer.begin());
    writer.write_bits({ .value_ = 0, .bit_count_ = offset });
    codes::write_varint(writer, value);
    codes::write_sleb128(writer, signed_value);
    codes::write_zigzag_uleb128(writer, signed_value);
    codes::write_fibonacci(writer, positive);
    codes::write_omega(writer, positive);
    codes::write_exp_golomb(writer, value, order);
    (void)writer.finish();
    auto const matches = [](auto status, auto expected) -> bool {
      return status.has_value() && *status.value_if() == expected;
    };
    dacoexec::bit_reader reader;
    if (!reader.reset(buffer, capacity * bits).has_value() || !matches(reader.read_bits(offset), std::uint64_t{ 0 })
        || !matches(codes::read_uleb128(reader), value) || !matches(codes::read_sleb128(reader), signed_value)
        || !matches(codes::read_zigzag_uleb128(reader), signed_value)
        || !matches(codes::read_fibonacci(reader), positive) || !matches(codes::read_omega(reader), positive)
        || !matches(codes::read_exp_golomb(reader, order), value)) {
      std::abort();
    }
  }
  return 0;
}
