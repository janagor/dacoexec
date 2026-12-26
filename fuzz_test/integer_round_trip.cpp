#include <array>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <dacoexec/bit.hpp>
#include <dacoexec/integer.hpp>
#include <span>

namespace {
void check_next(std::span<std::uint8_t const> &input)
{
  namespace codes = dacoexec::integer;
  constexpr unsigned bits = 8;
  constexpr unsigned orders = 64;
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
  // Plus Gamma (127), Delta (76), and bounded Rice and Golomb fields.
  constexpr std::size_t capacity = 128;
  std::array<std::byte, capacity> buffer{};
  dacoexec::bit_writer writer{ std::span(buffer) };
  auto const small = value & 63U;
  auto const divisor = order + 1;
  if (!writer.write_bits({ .value_ = 0, .bit_count_ = offset }).has_value()) { std::abort(); }
  if (!codes::write_varint(writer, value).has_value()) { std::abort(); }
  if (!codes::write_sleb128(writer, signed_value).has_value()) { std::abort(); }
  if (!codes::write_zigzag_uleb128(writer, signed_value).has_value()) { std::abort(); }
  if (!codes::write_fibonacci(writer, positive).has_value()) { std::abort(); }
  if (!codes::write_omega(writer, positive).has_value()) { std::abort(); }
  if (!codes::write_exp_golomb(writer, value, order).has_value()) { std::abort(); }
  if (!codes::write_gamma(writer, positive).has_value()) { std::abort(); }
  if (!codes::write_delta(writer, positive).has_value()) { std::abort(); }
  if (!codes::write_golomb(writer, small, divisor).has_value()) { std::abort(); }
  if (!codes::write_rice(writer, small, order).has_value()) { std::abort(); }
  auto const flush = writer.finish();
  if (!flush.has_value()) { std::abort(); }
  auto const length = ((capacity - writer.remaining_bytes()) * bits) - *flush.value_if();
  auto const matches = [](auto status, auto expected) -> bool {
    return status.has_value() && *status.value_if() == expected;
  };
  dacoexec::bit_reader reader;
  if (!reader.reset(buffer, length).has_value() || !matches(reader.read_bits(offset), std::uint64_t{ 0 })
      || !matches(codes::read_uleb128(reader), value) || !matches(codes::read_sleb128(reader), signed_value)
      || !matches(codes::read_zigzag_uleb128(reader), signed_value) || !matches(codes::read_fibonacci(reader), positive)
      || !matches(codes::read_omega(reader), positive) || !matches(codes::read_exp_golomb(reader, order), value)
      || !matches(codes::read_gamma(reader), positive) || !matches(codes::read_delta(reader), positive)
      || !matches(codes::read_golomb(reader, divisor), small) || !matches(codes::read_rice(reader, order), small)
      || reader.remaining_bits() != 0) {
    std::abort();
  }
}
}// namespace

// NOLINTNEXTLINE(readability-identifier-naming) Entry point required by libFuzzer.
extern "C" auto LLVMFuzzerTestOneInput(std::uint8_t const *data, std::size_t size) -> int
{
  constexpr std::size_t limit = 4096;
  constexpr std::size_t max_values = limit / sizeof(std::uint64_t);
  if (size == 0 || size > limit) { return 0; }
  std::span input(data, size);
  for (std::size_t i = 0; i < max_values && !input.empty(); ++i) { check_next(input); }
  return 0;
}
