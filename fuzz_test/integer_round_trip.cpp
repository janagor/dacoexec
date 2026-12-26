#include <algorithm>
#include <array>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <dacoexec/bit.hpp>
#include <dacoexec/errc.hpp>
#include <dacoexec/integer.hpp>
#include <dacoexec/result.hpp>
#include <span>

namespace {
namespace codes = dacoexec::integer;
using dacoexec::errc;
using dacoexec::field;

void check_positive(std::uint64_t value)
{
  auto const mapped = codes::to_positive(value);
  if (value == UINT64_MAX) {
    if (mapped.error_if() == nullptr
        || *mapped.error_if() != dacoexec::failure{ errc::numeric_overflow, field::input }) {
      std::abort();
    }
  } else if (!mapped.has_value() || *mapped.value_if() != value + 1) {
    std::abort();
  }
  auto const inverse = codes::from_positive(value);
  if (value == 0) {
    if (inverse.error_if() == nullptr
        || *inverse.error_if() != dacoexec::failure{ errc::invalid_argument, field::input }) {
      std::abort();
    }
  } else if (!inverse.has_value() || *inverse.value_if() != value - 1) {
    std::abort();
  }
}

constexpr std::size_t sequence_limit = 8;
using source = std::span<std::uint64_t const>;
using writer_type = dacoexec::bit_writer<std::span<std::byte>>;

void expect_short(auto status)
{
  if (status.error_if() == nullptr
      || *status.error_if() != dacoexec::failure{ errc::capacity_exceeded, field::output }) {
    std::abort();
  }
}

template<class Write, class Read, class... Params>
void check_sequence(source words, Write write, Read read, Params... params)
{
  constexpr std::size_t bits = 8;
  // A positive input of at most 64 keeps unary fields bounded. Even at
  // order 63, no field needs more than 65 bits, including the prefix.
  constexpr std::size_t max_field_bits = 65;
  std::array<std::byte, sequence_limit * max_field_bits / bits> buffer{};
  writer_type writer{ buffer };
  if (!write(writer, words, params...).has_value()) { std::abort(); }
  auto const final = writer.finish();
  if (!final.has_value()) { std::abort(); }
  auto const used = buffer.size() - writer.remaining_bytes();
  auto const length = (used * bits) - *final.value_if();
  dacoexec::bit_reader reader;
  if (!reader.reset(buffer, length).has_value()) { std::abort(); }
  std::array<std::uint64_t, sequence_limit> output{};
  auto const values = std::span(output).first(words.size());
  if (!words.empty()) {
    expect_short(read(reader, words.size(), values.subspan(1), params...));
    if (reader.bit_offset() != 0 || used == 0) { std::abort(); }
  }
  if (!read(reader, words.size(), values, params...).has_value() || !std::ranges::equal(values, words)
      || reader.remaining_bits() != 0) {
    std::abort();
  }
  if (words.empty()) { return; }
  if (!reader.reset(buffer, length - 1).has_value()) { std::abort(); }
  auto const missing = read(reader, words.size(), values, params...);
  if (missing.error_if() == nullptr
      || *missing.error_if() != dacoexec::failure{ errc::truncated_input, field::input, length - 1 }) {
    std::abort();
  }
  writer_type short_writer{ std::span(buffer).first(used - 1) };
  auto const partial = write(short_writer, words, params...);
  if (partial.has_value()) {
    expect_short(short_writer.finish());
  } else {
    expect_short(partial);
  }
}

void check_sequences(std::span<std::uint8_t const> input)
{
  constexpr unsigned orders = 64;
  auto const order = input.front() % orders;
  auto const count = std::min(input.size(), input.back() % (sequence_limit + 1));
  std::array<std::uint64_t, sequence_limit> values{};
  std::ranges::transform(
    input.first(count), values.begin(), [](auto value) -> std::uint64_t { return 1U + (value % orders); });
  source const words = std::span(values).first(count);
  check_sequence(words, codes::write_gamma_sequence<writer_type, source &>, codes::read_gamma_sequence);
  check_sequence(words, codes::write_delta_sequence<writer_type, source &>, codes::read_delta_sequence);
  check_sequence(words, codes::write_fibonacci_sequence<writer_type, source &>, codes::read_fibonacci_sequence);
  check_sequence(words, codes::write_omega_sequence<writer_type, source &>, codes::read_omega_sequence);
  check_sequence(
    words, codes::write_exp_golomb_sequence<writer_type, source &>, codes::read_exp_golomb_sequence, order);
  check_sequence(
    words,
    codes::write_rice_sequence<writer_type, source &>,
    [](auto &reader, auto n, auto out, unsigned shift) -> auto {
      return codes::read_rice_sequence(reader, n, out, shift);
    },
    order);
  check_sequence(
    words,
    codes::write_golomb_sequence<writer_type, source &>,
    [](auto &reader, auto n, auto out, std::uint32_t divisor) -> auto {
      return codes::read_golomb_sequence(reader, n, out, divisor);
    },
    order + 1);
}

void check_next(std::span<std::uint8_t const> &input)
{
  constexpr unsigned bits = 8;
  constexpr unsigned orders = 64;
  auto const order = input.front() % orders;
  auto const offset = input.back() % bits;
  std::uint64_t value = 0;
  for (unsigned j = 0; j < sizeof(value) && !input.empty(); ++j) {
    value = (value << bits) | input.front();
    input = input.subspan(1);
  }
  check_positive(value);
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
  check_sequences(input);
  for (std::size_t i = 0; i < max_values && !input.empty(); ++i) { check_next(input); }
  return 0;
}
