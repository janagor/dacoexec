#include "support/integer_assertions.hpp"
#include <algorithm>
#include <array>
#include <bit>
#include <catch2/catch_test_macros.hpp>
#include <cstddef>
#include <cstdint>
#include <dacoexec/bit.hpp>
#include <dacoexec/detail/bit/codeword.hpp>
#include <dacoexec/errc.hpp>
#include <dacoexec/integer.hpp>
#include <dacoexec/result.hpp>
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

using dacoexec::test::valid_integer;
using dacoexec::test::reject_integer;

namespace {
namespace codes = dacoexec::integer;
using dacoexec::errc;


using bytes = std::vector<std::byte>;
constexpr unsigned byte_bits = 8;
constexpr unsigned word_bits = 64;
constexpr unsigned max_bytes = 10;
constexpr int example = 624485;
constexpr std::byte payload{ 0x7f };
}// namespace

TEST_CASE("Integer writers accept sinks for temporary codewords and bits", "[integer]")
{
  struct counted
  {
    unsigned count_ = 0;

    // NOLINTNEXTLINE(cppcoreguidelines-rvalue-reference-param-not-moved) Check temporary-only signatures.
    auto write_bit([[maybe_unused]] bool &&bit) -> dacoexec::result<void>
    {
      ++count_;
      return dacoexec::result<void>::success();
    }

    // NOLINTNEXTLINE(cppcoreguidelines-rvalue-reference-param-not-moved) Check temporary-only signatures.
    auto write_bits(dacoexec::bit_sequence &&bits) -> dacoexec::result<void>
    {
      count_ += bits.bit_count_;
      return dacoexec::result<void>::success();
    }
  };

  counted sink;
  REQUIRE(codes::write_fibonacci(sink, 1).has_value());
  REQUIRE(codes::write_gamma(sink, 1).has_value());
  REQUIRE(codes::write_rice(sink, 1, 0).has_value());
  REQUIRE(codes::write_uleb128(sink, 0).has_value());
  CHECK(sink.count_ == (2 + 1 + 2 + byte_bits));
}

TEST_CASE("Canonical LEB128 examples and distinct ZigZag", "[integer]")
{
  bytes data;
  dacoexec::bit_writer out(std::back_inserter(data));
  REQUIRE(codes::write_varint(out, example).has_value());
  REQUIRE(codes::write_sleb128(out, -example).has_value());
  REQUIRE(codes::write_zigzag_uleb128(out, -1).has_value());
  REQUIRE(codes::write_sleb128(out, -1).has_value());
  CHECK(valid_integer(out.finish()) == 0);
  CHECK(data
        == bytes{ std::byte{ 0xe5 },
          std::byte{ 0x8e },
          std::byte{ 0x26 },
          std::byte{ 0x9b },
          std::byte{ 0xf1 },
          std::byte{ 0x59 },
          std::byte{ 1 },
          std::byte{ 0x7f } });
  dacoexec::bit_reader reader;
  REQUIRE(reader.reset(data, data.size() * byte_bits).has_value());
  CHECK(valid_integer(codes::read_uleb128(reader)) == example);
  CHECK(valid_integer(codes::read_sleb128(reader)) == -example);
  CHECK(valid_integer(codes::read_zigzag_uleb128(reader)) == -1);
  CHECK(valid_integer(codes::read_sleb128(reader)) == -1);
  CHECK(reader.remaining_bits() == 0);
}

TEST_CASE("LEB128 rejects redundant groups, impossible signs and continuation past ten octets", "[integer]")
{
  for (auto byte : { std::byte{ 0x80 }, std::byte{ 0xff } }) {
    bytes data(max_bytes + 1, byte);
    for (unsigned length = 0; length < max_bytes * byte_bits; ++length) {
      dacoexec::bit_reader reader;
      REQUIRE(reader.reset(data, length).has_value());
      reject_integer(codes::read_sleb128(reader), errc::truncated_input);
      dacoexec::bit_reader other;
      REQUIRE(other.reset(data, length).has_value());
      reject_integer(codes::read_varint(other), errc::truncated_input);
    }
    dacoexec::bit_reader too_long;
    REQUIRE(too_long.reset(data, data.size() * byte_bits).has_value());
    reject_integer(codes::read_varint(too_long), errc::numeric_overflow);
    CHECK(too_long.remaining_bits() == 8);
    data.at(max_bytes - 1) = std::byte{ 2 };
    dacoexec::bit_reader bad_high;
    REQUIRE(bad_high.reset(data, data.size() * byte_bits).has_value());
    reject_integer(codes::read_uleb128(bad_high), errc::numeric_overflow);
    data.at(max_bytes - 1) = std::byte{ 1 };
    dacoexec::bit_reader bad_sign;
    REQUIRE(bad_sign.reset(data, data.size() * byte_bits).has_value());
    reject_integer(codes::read_sleb128(bad_sign), errc::numeric_overflow);
    data.at(max_bytes - 1) = std::byte{ 0 };
    dacoexec::bit_reader overlong;
    REQUIRE(overlong.reset(data, data.size() * byte_bits).has_value());
    reject_integer(codes::read_zigzag_uleb128(overlong), errc::invalid_payload);
    data.at(max_bytes - 1) = byte & payload;
    dacoexec::bit_reader redundant;
    REQUIRE(redundant.reset(data, data.size() * byte_bits).has_value());
    reject_integer(codes::read_sleb128(redundant), errc::invalid_payload);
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
        REQUIRE(out.write_bits({ .value_ = 0, .bit_count_ = offset }).has_value());
        REQUIRE(codes::write_uleb128(out, value).has_value());
        REQUIRE(codes::write_sleb128(out, signed_value).has_value());
        REQUIRE(codes::write_zigzag_uleb128(out, signed_value).has_value());
        auto const padding = valid_integer(out.finish());
        dacoexec::bit_reader reader;
        REQUIRE(reader.reset(data, (data.size() * byte_bits) - padding).has_value());
        CHECK(valid_integer(reader.read_bits(offset)) == 0);
        CHECK(valid_integer(codes::read_varint(reader)) == value);
        CHECK(valid_integer(codes::read_sleb128(reader)) == signed_value);
        CHECK(valid_integer(codes::read_zigzag_uleb128(reader)) == signed_value);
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
  REQUIRE(codes::write_fibonacci_sequence(out, input).has_value());
  REQUIRE(codes::write_omega_sequence(out, input).has_value());
  auto const padding = valid_integer(out.finish());
  CHECK(padding == 3);
  CHECK(data == bytes{ std::byte{ 0xd9 }, std::byte{ 0xd8 }, std::byte{ 0xd3 }, std::byte{ 0x51 }, std::byte{ 0x50 } });
  dacoexec::bit_reader reader;
  REQUIRE(reader.reset(data, (data.size() * byte_bits) - padding).has_value());
  std::array<std::uint64_t, 1> first{};
  CHECK(codes::read_fibonacci_sequence(reader, 1, first).has_value());
  CHECK(first.front() == 1);
  std::array<std::uint64_t, input.size()> output{};
  output.front() = first.front();
  REQUIRE(codes::read_fibonacci_sequence(reader, input.size() - 1, std::span(output).subspan(1)).has_value());
  CHECK(output == input);
  REQUIRE(codes::read_omega_sequence(reader, input.size(), output).has_value());
  CHECK(output == input);
  CHECK(reader.remaining_bits() == 0);
}

TEST_CASE("Universal codes check positive domains, truncation and overflow", "[integer]")
{
  bytes data;
  dacoexec::bit_writer out(std::back_inserter(data));

  reject_integer(codes::write_fibonacci(out, 0), dacoexec::errc::invalid_argument);
  reject_integer(codes::write_omega(out, 0), dacoexec::errc::invalid_argument);
  CHECK(valid_integer(out.finish()) == 0);
  CHECK(data.empty());
  constexpr unsigned capacity = 12;
  data.assign(capacity, ~std::byte{});
  dacoexec::bit_reader omega;
  REQUIRE(omega.reset(data, data.size() * byte_bits).has_value());
  reject_integer(codes::read_omega(omega), errc::numeric_overflow);
  for (auto digit : { std::byte{ 0 }, std::byte{ 0x55 } }) {
    data.assign(capacity, digit);
    dacoexec::bit_reader fib;
    REQUIRE(fib.reset(data, data.size() * byte_bits).has_value());
    reject_integer(codes::read_fibonacci(fib), errc::numeric_overflow);
  }
  for (auto decode : { codes::read_fibonacci, codes::read_omega }) {
    data.clear();
    dacoexec::bit_writer writer(std::back_inserter(data));
    if (decode == codes::read_fibonacci) {
      REQUIRE(codes::write_fibonacci(writer, UINT64_MAX).has_value());
    } else {
      REQUIRE(codes::write_omega(writer, UINT64_MAX).has_value());
    }
    auto const padding = valid_integer(writer.finish());
    auto const bits = (data.size() * byte_bits) - padding;
    for (std::size_t cut = 0; cut < bits; ++cut) {
      dacoexec::bit_reader reader;
      REQUIRE(reader.reset(data, cut).has_value());
      reject_integer(decode(reader), errc::truncated_input);
    }
    dacoexec::bit_reader full;
    REQUIRE(full.reset(data, bits).has_value());
    CHECK(valid_integer(decode(full)) == UINT64_MAX);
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
      REQUIRE(writer.write_bits({ .value_ = 0, .bit_count_ = offset }).has_value());
      REQUIRE(codes::write_exp_golomb_sequence(writer, values, order).has_value());
      REQUIRE(codes::write_omega(writer, UINT64_MAX).has_value());
      REQUIRE(codes::write_fibonacci(writer, UINT64_MAX).has_value());
      REQUIRE(writer.write_bit(true).has_value());
      auto const padding = valid_integer(writer.finish());
      dacoexec::bit_reader reader;
      REQUIRE(reader.reset(data, (data.size() * byte_bits) - padding).has_value());
      CHECK(valid_integer(reader.read_bits(offset)) == 0);
      std::array<std::uint64_t, values.size()> decoded{};
      CHECK(codes::read_exp_golomb_sequence(reader, values.size(), decoded, order).has_value());
      CHECK(decoded == values);
      CHECK(valid_integer(codes::read_omega(reader)) == UINT64_MAX);
      CHECK(valid_integer(codes::read_fibonacci(reader)) == UINT64_MAX);
      CHECK(reader.remaining_bits() == 1);
      CHECK(valid_integer(reader.read_bit()));
    }
  }
}

TEST_CASE("Exp-Golomb validates order before I/O, even on empty sequences", "[integer]")
{
  bytes data;
  dacoexec::bit_writer writer(std::back_inserter(data));
  dacoexec::bit_reader reader;
  REQUIRE(reader.reset(data, 0).has_value());
  std::vector<std::uint64_t> output;

  reject_integer(codes::write_exp_golomb(writer, 0, word_bits), dacoexec::errc::invalid_argument);
  reject_integer(codes::write_exp_golomb_sequence(writer, output, word_bits), dacoexec::errc::invalid_argument);
  reject_integer(codes::read_exp_golomb(reader, word_bits), errc::invalid_argument);
  reject_integer(codes::read_exp_golomb_sequence(reader, 0, output, word_bits), errc::invalid_argument);
  CHECK(valid_integer(writer.finish()) == 0);
  CHECK(data.empty());
  CHECK(output.empty());
}

TEST_CASE("Exp-Golomb reports overflow before missing low bits and detects every short maximum", "[integer]")
{
  for (unsigned order = 0; order < word_bits; ++order) {
    auto const zeros = word_bits - order;
    bytes data;
    dacoexec::bit_writer writer(std::back_inserter(data));
    REQUIRE(codes::write_exp_golomb(writer, UINT64_MAX, order).has_value());
    auto const padding = valid_integer(writer.finish());
    auto const bits = (data.size() * byte_bits) - padding;
    CHECK(bits == 1 + zeros + word_bits);
    for (std::size_t cut = 0; cut < bits; ++cut) {
      dacoexec::bit_reader reader;
      REQUIRE(reader.reset(data, cut).has_value());
      reject_integer(codes::read_exp_golomb(reader, order), errc::truncated_input);
    }
    // Set the final gamma suffix bit. The quotient alone no longer fits.
    auto const last = zeros * 2;
    data.at(last / byte_bits) |= ~payload >> (last % byte_bits);
    dacoexec::bit_reader bad_suffix;
    REQUIRE(bad_suffix.reset(data, last + 1).has_value());
    reject_integer(codes::read_exp_golomb(bad_suffix, order), errc::numeric_overflow);
    std::ranges::fill(data, std::byte{});
    dacoexec::bit_reader bad_width;
    REQUIRE(bad_width.reset(data, zeros + 1).has_value());
    reject_integer(codes::read_exp_golomb(bad_width, order), errc::numeric_overflow);
  }
}

TEST_CASE("Counted sequences retain complete values on truncation and propagate client failures", "[integer]")
{
  bytes data;
  dacoexec::bit_writer writer(std::back_inserter(data));
  std::istringstream input("1 2 3");
  REQUIRE(codes::write_fibonacci_sequence(writer, std::ranges::istream_view<std::uint64_t>(input)).has_value());
  auto const padding = valid_integer(writer.finish());
  dacoexec::bit_reader reader;
  REQUIRE(reader.reset(data, (data.size() * byte_bits) - padding).has_value());
  std::vector<std::uint64_t> output;
  REQUIRE(codes::read_fibonacci_sequence(reader, 0, output).has_value());
  CHECK(output.empty());
  output.resize(4);
  reject_integer(codes::read_fibonacci_sequence(reader, 4, output), errc::truncated_input);
  CHECK(output == std::vector<std::uint64_t>{ 1, 2, 3, 0 });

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
  reject_integer(codes::write_omega(failing, 1), dacoexec::errc::invalid_state);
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
    REQUIRE(codes::write_uleb128(writer, value).has_value());
    REQUIRE(codes::write_sleb128(writer, signed_value).has_value());
    REQUIRE(codes::write_zigzag_uleb128(writer, signed_value).has_value());
    REQUIRE(codes::write_fibonacci(writer, positive).has_value());
    REQUIRE(codes::write_omega(writer, positive).has_value());
    REQUIRE(codes::write_exp_golomb(writer, value, order).has_value());
    auto const padding = valid_integer(writer.finish());
    CHECK((data.size() * byte_bits) - padding == bits);
    CHECK(std::ranges::equal(data, expected));
    dacoexec::bit_reader reader;
    REQUIRE(reader.reset(expected, bits).has_value());
    CHECK(valid_integer(codes::read_varint(reader)) == value);
    CHECK(valid_integer(codes::read_sleb128(reader)) == signed_value);
    CHECK(valid_integer(codes::read_zigzag_uleb128(reader)) == signed_value);
    CHECK(valid_integer(codes::read_fibonacci(reader)) == positive);
    CHECK(valid_integer(codes::read_omega(reader)) == positive);
    CHECK(valid_integer(codes::read_exp_golomb(reader, order)) == value);
    CHECK(reader.remaining_bits() == 0);
  }
}
