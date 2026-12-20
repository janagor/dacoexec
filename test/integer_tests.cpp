#include "error_test_utils.hpp"
#include <algorithm>
#include <array>
#include <bit>
#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers.hpp>
#include <cstddef>
#include <cstdint>
#include <dacoexec/bit.hpp>
#include <dacoexec/error.hpp>
#include <dacoexec/integer.hpp>
#include <exception>
#include <filesystem>
#include <fstream>
#include <ios>
#include <iterator>
#include <ranges>
#include <span>
#include <sstream>
#include <string>
#include <vector>

namespace {
namespace codes = dacoexec::integer;
using dacoexec::errc;
using dacoexec::exception;
using dacoexec::test::error_is;
using bytes = std::vector<std::byte>;
constexpr unsigned byte_bits = 8;
constexpr unsigned word_bits = 64;
constexpr unsigned max_bytes = 10;
constexpr int example = 624485;
constexpr std::byte payload{ 0x7f };
}// namespace

TEST_CASE("Canonical LEB128 examples and distinct ZigZag", "[integer]")
{
  bytes data;
  dacoexec::bit_writer out(std::back_inserter(data));
  codes::write_varint(out, example);
  codes::write_sleb128(out, -example);
  codes::write_zigzag_uleb128(out, -1);
  codes::write_sleb128(out, -1);
  CHECK(out.finish() == 0);
  CHECK(data
        == bytes{ std::byte{ 0xe5 },
          std::byte{ 0x8e },
          std::byte{ 0x26 },
          std::byte{ 0x9b },
          std::byte{ 0xf1 },
          std::byte{ 0x59 },
          std::byte{ 1 },
          std::byte{ 0x7f } });
  dacoexec::bit_reader reader(data, data.size() * byte_bits);
  CHECK(codes::read_uleb128(reader) == example);
  CHECK(codes::read_sleb128(reader) == -example);
  CHECK(codes::read_zigzag_uleb128(reader) == -1);
  CHECK(codes::read_sleb128(reader) == -1);
  CHECK(reader.remaining_bits() == 0);
}

TEST_CASE("LEB128 rejects redundant groups, impossible signs and continuation past ten octets", "[integer]")
{
  auto const invalid = error_is(errc::invalid_payload);
  auto const overflow = error_is(errc::numeric_overflow);
  auto const truncated = error_is(errc::truncated_input);
  for (auto byte : { std::byte{ 0x80 }, std::byte{ 0xff } }) {
    bytes data(max_bytes + 1, byte);
    for (unsigned length = 0; length < max_bytes * byte_bits; ++length) {
      dacoexec::bit_reader reader(data, length);
      CHECK_THROWS_MATCHES(codes::read_sleb128(reader), exception, truncated);
      dacoexec::bit_reader other(data, length);
      CHECK_THROWS_MATCHES(codes::read_varint(other), exception, truncated);
    }
    dacoexec::bit_reader too_long(data, data.size() * byte_bits);
    CHECK_THROWS_MATCHES(codes::read_varint(too_long), exception, overflow);
    CHECK(too_long.remaining_bits() == 8);
    data.at(max_bytes - 1) = std::byte{ 2 };
    dacoexec::bit_reader bad_high(data, data.size() * byte_bits);
    CHECK_THROWS_MATCHES(codes::read_uleb128(bad_high), exception, overflow);
    data.at(max_bytes - 1) = std::byte{ 1 };
    dacoexec::bit_reader bad_sign(data, data.size() * byte_bits);
    CHECK_THROWS_MATCHES(codes::read_sleb128(bad_sign), exception, overflow);
    data.at(max_bytes - 1) = std::byte{ 0 };
    dacoexec::bit_reader overlong(data, data.size() * byte_bits);
    CHECK_THROWS_MATCHES(codes::read_zigzag_uleb128(overlong), exception, invalid);
    data.at(max_bytes - 1) = byte & payload;
    dacoexec::bit_reader redundant(data, data.size() * byte_bits);
    CHECK_THROWS_MATCHES(codes::read_sleb128(redundant), exception, invalid);
  }
}

TEST_CASE("LEB128 signed and unsigned boundaries concatenate at any bit offset", "[integer]")
{
  for (unsigned offset = 0; offset < byte_bits; ++offset) {
    for (unsigned power = 0; power < word_bits; ++power) {
      auto const bit = std::uint64_t{ 1 } << power;
      for (auto value : { bit, bit - 1, ~bit, ~(bit - 1) }) {
        auto const signed_value = std::bit_cast<std::int64_t>(value);
        bytes data;
        dacoexec::bit_writer out(std::back_inserter(data));
        out.write_bits({ .value_ = 0, .bit_count_ = offset });
        codes::write_uleb128(out, value);
        codes::write_sleb128(out, signed_value);
        codes::write_zigzag_uleb128(out, signed_value);
        auto const padding = out.finish();
        dacoexec::bit_reader reader(data, (data.size() * byte_bits) - padding);
        CHECK(reader.read_bits(offset) == 0);
        CHECK(codes::read_varint(reader) == value);
        CHECK(codes::read_sleb128(reader) == signed_value);
        CHECK(codes::read_zigzag_uleb128(reader) == signed_value);
        CHECK(reader.remaining_bits() == 0);
      }
    }
  }
}

TEST_CASE("Fibonacci and omega have exact low-weight and nested prefix order", "[integer]")
{
  // 11 011 0011 1011 00011 then 0 100 110 101000 101010
  constexpr std::array<std::uint64_t, 5> input{ 1, 2, 3, 4, 5 };
  bytes data;
  dacoexec::bit_writer out(std::back_inserter(data));
  codes::write_fibonacci_sequence(out, input);
  codes::write_omega_sequence(out, input);
  auto const padding = out.finish();
  CHECK(padding == 3);
  CHECK(data == bytes{ std::byte{ 0xd9 }, std::byte{ 0xd8 }, std::byte{ 0xd3 }, std::byte{ 0x51 }, std::byte{ 0x50 } });
  dacoexec::bit_reader reader(data, (data.size() * byte_bits) - padding);
  std::array<std::uint64_t, 1> first{};
  CHECK(codes::read_fibonacci_sequence(reader, 1, first.begin()) == first.end());
  CHECK(first.front() == 1);
  std::vector<std::uint64_t> output{ first.front() };
  codes::read_fibonacci_sequence(reader, input.size() - 1, std::back_inserter(output));
  CHECK(std::ranges::equal(output, input));
  output.clear();
  codes::read_omega_sequence(reader, input.size(), std::back_inserter(output));
  CHECK(std::ranges::equal(output, input));
  CHECK(reader.remaining_bits() == 0);
}

TEST_CASE("Universal codes check positive domains, truncation and overflow", "[integer]")
{
  bytes data;
  dacoexec::bit_writer out(std::back_inserter(data));
  auto const invalid = error_is(errc::invalid_argument);
  CHECK_THROWS_MATCHES(codes::write_fibonacci(out, 0), exception, invalid);
  CHECK_THROWS_MATCHES(codes::write_omega(out, 0), exception, invalid);
  CHECK(out.finish() == 0);
  CHECK(data.empty());
  constexpr unsigned capacity = 12;
  auto const overflow = error_is(errc::numeric_overflow);
  auto const truncated = error_is(errc::truncated_input);
  data.assign(capacity, ~std::byte{});
  dacoexec::bit_reader omega(data, data.size() * byte_bits);
  CHECK_THROWS_MATCHES(codes::read_omega(omega), exception, overflow);
  for (auto digit : { std::byte{ 0 }, std::byte{ 0x55 } }) {
    data.assign(capacity, digit);
    dacoexec::bit_reader fib(data, data.size() * byte_bits);
    CHECK_THROWS_MATCHES(codes::read_fibonacci(fib), exception, overflow);
  }
  for (auto decode : { codes::read_fibonacci, codes::read_omega }) {
    data.clear();
    dacoexec::bit_writer writer(std::back_inserter(data));
    if (decode == codes::read_fibonacci) {
      codes::write_fibonacci(writer, UINT64_MAX);
    } else {
      codes::write_omega(writer, UINT64_MAX);
    }
    auto const padding = writer.finish();
    auto const bits = (data.size() * byte_bits) - padding;
    for (std::size_t cut = 0; cut < bits; ++cut) {
      dacoexec::bit_reader reader(data, cut);
      CHECK_THROWS_MATCHES(decode(reader), exception, truncated);
    }
    dacoexec::bit_reader full(data, bits);
    CHECK(decode(full) == UINT64_MAX);
    CHECK(full.remaining_bits() == 0);
  }
}

TEST_CASE("Exp-Golomb handles all orders and the 129-bit maximum without touching the next code", "[integer]")
{
  constexpr std::array<std::uint64_t, 6> values{ 0, 1, 2, UINT64_MAX / 2, UINT64_MAX - 1, UINT64_MAX };
  for (unsigned order = 0; order < word_bits; ++order) {
    for (unsigned offset = 0; offset < byte_bits; ++offset) {
      bytes data;
      dacoexec::bit_writer writer(std::back_inserter(data));
      writer.write_bits({ .value_ = 0, .bit_count_ = offset });
      codes::write_exp_golomb_sequence(writer, values, order);
      codes::write_omega(writer, UINT64_MAX);
      codes::write_fibonacci(writer, UINT64_MAX);
      writer.write_bit(true);
      auto const padding = writer.finish();
      dacoexec::bit_reader reader(data, (data.size() * byte_bits) - padding);
      CHECK(reader.read_bits(offset) == 0);
      std::array<std::uint64_t, values.size()> decoded{};
      CHECK(codes::read_exp_golomb_sequence(reader, values.size(), decoded.begin(), order) == decoded.end());
      CHECK(decoded == values);
      CHECK(codes::read_omega(reader) == UINT64_MAX);
      CHECK(codes::read_fibonacci(reader) == UINT64_MAX);
      CHECK(reader.remaining_bits() == 1);
      CHECK(reader.read_bit());
    }
  }
}

TEST_CASE("Exp-Golomb validates order before I/O, even on empty sequences", "[integer]")
{
  bytes data;
  dacoexec::bit_writer writer(std::back_inserter(data));
  dacoexec::bit_reader reader(data, 0);
  std::vector<std::uint64_t> output;
  auto const invalid = error_is(errc::invalid_argument);
  CHECK_THROWS_MATCHES(codes::write_exp_golomb(writer, 0, word_bits), exception, invalid);
  CHECK_THROWS_MATCHES(codes::write_exp_golomb_sequence(writer, output, word_bits), exception, invalid);
  CHECK_THROWS_MATCHES(codes::read_exp_golomb(reader, word_bits), exception, invalid);
  CHECK_THROWS_MATCHES(
    codes::read_exp_golomb_sequence(reader, 0, std::back_inserter(output), word_bits), exception, invalid);
  CHECK(writer.finish() == 0);
  CHECK(data.empty());
  CHECK(output.empty());
}

TEST_CASE("Exp-Golomb reports overflow before missing low bits and detects every short maximum", "[integer]")
{
  auto const overflow = error_is(errc::numeric_overflow);
  auto const truncated = error_is(errc::truncated_input);
  for (unsigned order = 0; order < word_bits; ++order) {
    auto const zeros = word_bits - order;
    bytes data;
    dacoexec::bit_writer writer(std::back_inserter(data));
    codes::write_exp_golomb(writer, UINT64_MAX, order);
    auto const padding = writer.finish();
    auto const bits = (data.size() * byte_bits) - padding;
    CHECK(bits == 1 + zeros + word_bits);
    for (std::size_t cut = 0; cut < bits; ++cut) {
      dacoexec::bit_reader reader(data, cut);
      CHECK_THROWS_MATCHES(codes::read_exp_golomb(reader, order), exception, truncated);
    }
    // Set the final gamma suffix bit. The quotient alone no longer fits.
    auto const last = zeros * 2;
    data.at(last / byte_bits) |= ~payload >> (last % byte_bits);
    dacoexec::bit_reader bad_suffix(data, last + 1);
    CHECK_THROWS_MATCHES(codes::read_exp_golomb(bad_suffix, order), exception, overflow);
    std::ranges::fill(data, std::byte{});
    dacoexec::bit_reader bad_width(data, zeros + 1);
    CHECK_THROWS_MATCHES(codes::read_exp_golomb(bad_width, order), exception, overflow);
  }
}

TEST_CASE("Counted sequences retain complete values on truncation and propagate client failures", "[integer]")
{
  bytes data;
  dacoexec::bit_writer writer(std::back_inserter(data));
  std::istringstream input("1 2 3");
  codes::write_fibonacci_sequence(writer, std::ranges::istream_view<std::uint64_t>(input));
  auto const padding = writer.finish();
  dacoexec::bit_reader reader(data, (data.size() * byte_bits) - padding);
  std::vector<std::uint64_t> output;
  codes::read_fibonacci_sequence(reader, 0, std::back_inserter(output));
  CHECK(output.empty());
  CHECK_THROWS_MATCHES(
    codes::read_fibonacci_sequence(reader, 4, std::back_inserter(output)), exception, error_is(errc::truncated_input));
  CHECK(output == std::vector<std::uint64_t>{ 1, 2, 3 });

  struct failure : std::exception
  {
  };

  struct sink
  {
    using value_type = std::byte;

    static auto push_back([[maybe_unused]] std::byte value) -> void { throw failure{}; }
  } destination;

  dacoexec::bit_writer failing(std::back_inserter(destination));
  CHECK_THROWS_AS(codes::write_varint(failing, 0), failure);
  CHECK_THROWS_MATCHES(codes::write_omega(failing, 1), exception, error_is(errc::invalid_state));
}

TEST_CASE("Mixed integer streams match the pinned arbitrary-precision fixtures offline", "[integer]")
{
  struct record
  {
    std::uint64_t value_;
    std::int64_t signed_value_;
    unsigned order_;
    unsigned bits_;
  };

  constexpr std::array<record, 4> fixtures{ { { .value_ = 0, .signed_value_ = 0, .order_ = 0, .bits_ = 28 },
    { .value_ = example, .signed_value_ = -example, .order_ = 3, .bits_ = 168 },
    { .value_ = UINT64_MAX, .signed_value_ = INT64_MIN, .order_ = 0, .bits_ = 538 },
    { .value_ = UINT64_MAX, .signed_value_ = INT64_MAX, .order_ = 63, .bits_ = 475 } } };
  for (std::size_t index = 0; index < fixtures.size(); ++index) {
    auto const [value, signed_value, order, bits] = fixtures.at(index);
    std::ifstream file(
      std::filesystem::path(DACOEXEC_FIXTURE_DIR) / "integer" / (std::to_string(index) + ".bin"), std::ios::binary);
    REQUIRE(file.is_open());
    std::vector<char> const raw{ std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>() };
    auto const expected = std::as_bytes(std::span(raw));
    auto const positive = value == 0 ? 1 : value;
    bytes data;
    dacoexec::bit_writer writer(std::back_inserter(data));
    codes::write_uleb128(writer, value);
    codes::write_sleb128(writer, signed_value);
    codes::write_zigzag_uleb128(writer, signed_value);
    codes::write_fibonacci(writer, positive);
    codes::write_omega(writer, positive);
    codes::write_exp_golomb(writer, value, order);
    auto const padding = writer.finish();
    CHECK((data.size() * byte_bits) - padding == bits);
    CHECK(std::ranges::equal(data, expected));
    dacoexec::bit_reader reader(expected, bits);
    CHECK(codes::read_varint(reader) == value);
    CHECK(codes::read_sleb128(reader) == signed_value);
    CHECK(codes::read_zigzag_uleb128(reader) == signed_value);
    CHECK(codes::read_fibonacci(reader) == positive);
    CHECK(codes::read_omega(reader) == positive);
    CHECK(codes::read_exp_golomb(reader, order) == value);
    CHECK(reader.remaining_bits() == 0);
  }
}
