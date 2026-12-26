#include "error_test_utils.hpp"
#include <catch2/catch_message.hpp>
#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers.hpp>
#include <cstddef>
#include <cstdint>
#include <dacoexec/bit.hpp>
#include <dacoexec/detail/bit/input.hpp>
#include <dacoexec/detail/timeseries/timestamp.hpp>
#include <dacoexec/detail/timeseries/value.hpp>
#include <dacoexec/error.hpp>
#include <dacoexec/timeseries.hpp>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <limits>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace {
namespace fields = dacoexec::detail::timeseries;
namespace ts = dacoexec::timeseries;
using samples = std::vector<ts::sample>;
using dacoexec::errc;
using dacoexec::exception;
using dacoexec::test::error_is;
using bytes = std::vector<std::byte>;
constexpr auto maximum = std::numeric_limits<std::uint64_t>::max();
}// namespace

// NOLINTBEGIN(readability-magic-numbers,cppcoreguidelines-avoid-magic-numbers) Wire boundary examples.
TEST_CASE("Shared bit input keeps split fields atomic", "[timeseries]")
{
  bytes const wire(9, std::byte{ 0xa5 });
  dacoexec::detail::bit::input reader;
  CHECK_FALSE(reader.read_bits(0).has_value());
  for (std::size_t cut = 1; cut < 65; ++cut) {
    REQUIRE(reader.reset(wire, cut).has_value());
    auto const first = reader.read_bit();
    REQUIRE(first.value_if());
    CHECK(*first.value_if());
    auto const missing = reader.read_bits(64);
    REQUIRE(missing.error_if());
    CHECK(*missing.error_if() == dacoexec::failure{ errc::truncated_input, dacoexec::field::input, cut });
    CHECK(reader.bit_offset() == 1);
    CHECK(reader.remaining_bits() == cut - 1);
  }
  REQUIRE(reader.reset(wire, 65).has_value());
  REQUIRE(reader.read_bit().has_value());
  auto const complete = reader.read_bits(64);
  REQUIRE(complete.value_if());
  CHECK(*complete.value_if() == 0x4b4b4b4b4b4b4b4bULL);
  CHECK_FALSE(reader.reset(wire, 73).has_value());
  CHECK_FALSE(reader.read_bit().has_value());
}

TEST_CASE("Timestamp changes use shortest signed fields", "[timeseries]")
{
  for (auto const width : { 7U, 9U, 12U, 64U }) {
    auto const limit = std::uint64_t{ 1 } << (width - 1);
    for (auto const delta : { fields::change{ .magnitude_ = limit, .negative_ = true },
           fields::change{ .magnitude_ = limit - 1, .negative_ = false } }) {
      bytes encoded;
      dacoexec::bit_writer writer(std::back_inserter(encoded));
      fields::write_change(writer, delta);
      auto const padding = writer.finish();
      auto const prefix = 2U + (width > 7 ? 1U : 0U) + (width > 9 ? 1U : 0U);
      CHECK((encoded.size() * 8) - padding == width + prefix);
      dacoexec::detail::bit::input cursor;
      REQUIRE(cursor.reset(encoded, width + prefix).has_value());
      auto const checked = fields::read_change(cursor);
      REQUIRE(checked.value_if());
      CHECK(checked.value_if()->negative_ == delta.negative_);
      CHECK(checked.value_if()->magnitude_ == delta.magnitude_);
      for (unsigned cut = 1; cut < width + prefix; ++cut) {
        REQUIRE(cursor.reset(encoded, cut).has_value());
        auto const missing = fields::read_change(cursor);
        REQUIRE(missing.error_if());
        CHECK(*missing.error_if() == dacoexec::failure{ errc::truncated_input, dacoexec::field::input, cut });
      }
      dacoexec::bit_reader reader(encoded, width + prefix);
      auto const result = fields::read_change(reader);
      CHECK(result.negative_ == delta.negative_);
      CHECK(result.magnitude_ == delta.magnitude_);
    }
  }
  bytes encoded;
  dacoexec::bit_writer writer(std::back_inserter(encoded));
  CHECK_THROWS_MATCHES(fields::write_change(writer, { maximum, true }), exception, error_is(errc::numeric_overflow));
  CHECK_THROWS_MATCHES(
    fields::write_change(writer, { (maximum / 2) + 1, false }), exception, error_is(errc::numeric_overflow));
}

TEST_CASE("Value windows persist across unchanged samples and reuse contained XOR bits", "[timeseries]")
{
  // 0x90 opens bits 7..4, then 0x10 and 0x80 both fit that original window.
  std::vector<std::uint64_t> const words{ 0, 0x90, 0x90, 0x80, 0, maximum, 0 };
  fields::values encoder;
  bytes wire;
  dacoexec::bit_writer writer(std::back_inserter(wire));
  for (auto bits : words) { encoder.write(writer, bits); }
  auto const padding = writer.finish();
  CHECK((wire.size() * 8) - padding == 64 + 18 + 1 + 6 + 6 + 78 + 66);
  dacoexec::detail::bit::input cursor;
  REQUIRE(cursor.reset(wire, (wire.size() * 8) - padding).has_value());
  fields::values checked;
  for (auto bits : words) {
    auto const value = checked.read(cursor);
    REQUIRE(value.value_if());
    CHECK(*value.value_if() == bits);
  }
  CHECK(cursor.remaining_bits() == 0);
  dacoexec::bit_reader reader(wire, (wire.size() * 8) - padding);
  fields::values decoder;
  for (auto bits : words) { CHECK(decoder.read(reader) == bits); }
  CHECK(reader.remaining_bits() == 0);
}

TEST_CASE("Value windows reject reuse before definition and impossible width sums", "[timeseries]")
{
  for (auto tag : { std::byte{ 0x80 }, std::byte{ 0xff } }) {
    bytes wire(8);
    wire.push_back(tag);
    wire.push_back(std::byte{ 0xff });
    dacoexec::detail::bit::input cursor;
    REQUIRE(cursor.reset(wire, 80).has_value());
    fields::values checked;
    REQUIRE(checked.read(cursor).has_value());
    auto const invalid = checked.read(cursor);
    REQUIRE(invalid.error_if());
    CHECK(*invalid.error_if()
          == dacoexec::failure{
            errc::invalid_payload, dacoexec::field::value_window, tag == std::byte{ 0x80 } ? 64U : 66U });
    dacoexec::bit_reader reader(wire, 80);
    fields::values decoder;
    CHECK(decoder.read(reader) == 0);
    CHECK_THROWS_MATCHES(decoder.read(reader), exception, error_is(errc::invalid_payload));
  }
}

TEST_CASE("Sample blocks match independent timestamps and binary64 payloads", "[timeseries]")
{
  std::ifstream records(std::filesystem::path(DACOEXEC_FIXTURE_DIR) / "timeseries" / "blocks.txt");
  REQUIRE(records.good());
  constexpr std::string_view digits = "0123456789abcdef";
  std::size_t cases = 0;
  for (std::size_t count = 0; records >> count; ++cases) {
    REQUIRE(count <= 256);
    samples points(count);
    for (auto &point : points) { records >> point.timestamp_ >> point.value_bits_; }
    std::string hex;
    REQUIRE(static_cast<bool>(records >> hex));
    REQUIRE(hex.size() % 2 == 0);
    bytes expected;
    for (std::size_t i = 0; i < hex.size(); i += 2) {
      auto const high = digits.find(hex.at(i));
      auto const low = digits.find(hex.at(i + 1));
      REQUIRE(high < 16);
      REQUIRE(low < 16);
      expected.push_back(static_cast<std::byte>((high << 4U) | low));
    }
    CAPTURE(cases);
    CHECK(ts::encode(points) == expected);
    CHECK(ts::decode(expected, count) == points);
    if (count <= 7) {
      for (std::size_t cut = 0; cut < expected.size(); ++cut) {
        CHECK_THROWS_MATCHES(
          ts::decode(std::span(expected).first(cut), count), exception, error_is(errc::truncated_input));
      }
    }
  }
  CHECK(cases == 88);
}

TEST_CASE("Blocks require exact extent, zero alignment and bounded sample counts", "[timeseries]")
{
  CHECK(ts::encode({}).empty());
  CHECK(ts::decode({}, 0, { 0, 0 }).empty());
  CHECK_THROWS_MATCHES(ts::decode(bytes(1), 0), exception, error_is(errc::invalid_payload));
  samples const points(2, ts::sample{});
  auto wire = ts::encode(points);
  CHECK(wire == bytes(25));
  CHECK(ts::decode(wire, 2, { 25, 2 }) == points);
  CHECK(ts::decode(wire, 2, { 26, 3 }) == points);
  CHECK_THROWS_MATCHES(ts::decode(wire, 2, { 24, 2 }), exception, error_is(errc::capacity_exceeded));
  CHECK_THROWS_MATCHES(ts::decode(wire, 2, { 25, 1 }), exception, error_is(errc::output_limit_exceeded));
  CHECK_THROWS_MATCHES(ts::decode(wire, 2, { 25, 0 }), exception, error_is(errc::output_limit_exceeded));
  CHECK_THROWS_MATCHES(
    ts::decode(wire, ts::default_sample_count + 1), exception, error_is(errc::output_limit_exceeded));
  constexpr auto huge = std::numeric_limits<std::size_t>::max();
  CHECK_THROWS_MATCHES(ts::decode({}, huge, { 0, huge }), exception, error_is(errc::numeric_overflow));
  wire.back() = std::byte{ 1 };
  CHECK_THROWS_MATCHES(ts::decode(wire, 2), exception, error_is(errc::invalid_payload));
  wire.back() = std::byte{ 0 };
  wire.emplace_back();
  CHECK_THROWS_MATCHES(ts::decode(wire, 2), exception, error_is(errc::invalid_payload));
  samples const constant(ts::default_sample_count, ts::sample{});
  CHECK(ts::decode(ts::encode(constant), constant.size()) == constant);
}

TEST_CASE("Timestamp arithmetic rejects backwards ticks and unrepresentable changes", "[timeseries]")
{
  CHECK_THROWS_MATCHES(ts::encode(samples{ { 1, 0 }, { 0, 0 } }), exception, error_is(errc::invalid_argument));
  CHECK_THROWS_MATCHES(
    ts::encode(samples{ { 0, 0 }, { 0, 0 }, { (maximum / 2) + 1, 0 } }), exception, error_is(errc::numeric_overflow));
  CHECK_THROWS_MATCHES(
    ts::encode(samples{ { 0, 0 }, { maximum, 0 }, { maximum, 0 } }), exception, error_is(errc::numeric_overflow));
  auto wire = ts::encode(samples{ {}, { .timestamp_ = maximum, .value_bits_ = 0 } });
  wire.front() = std::byte{ 1 };
  CHECK_THROWS_MATCHES(ts::decode(wire, 2), exception, error_is(errc::numeric_overflow));
  wire.front() = std::byte{ 0 };
  CHECK_THROWS_MATCHES(ts::decode(wire, 3), exception, error_is(errc::numeric_overflow));
  // After unchanged value, 10 and signed +1 overflow the previous interval.
  wire.back() = std::byte{ 0x40 };
  wire.push_back(std::byte{ 0x40 });
  CHECK_THROWS_MATCHES(ts::decode(wire, 3), exception, error_is(errc::numeric_overflow));
  // The same layout with a zero interval and signed -1 would go backwards.
  wire = bytes(24);
  wire.push_back(std::byte{ 0x5f });
  wire.push_back(std::byte{ 0xc0 });
  CHECK_THROWS_MATCHES(ts::decode(wire, 3), exception, error_is(errc::numeric_overflow));
}

TEST_CASE("Nonminimal changes and redundant windows are malformed", "[timeseries]")
{
  auto const reject = [](std::size_t count, std::string_view suffix) -> void {
    bytes wire(24);
    dacoexec::bit_writer writer(std::back_inserter(wire));
    for (auto bit : suffix) { writer.write_bit(bit == '1'); }
    static_cast<void>(writer.finish());
    CHECK_THROWS_MATCHES(ts::decode(wire, count), exception, error_is(errc::invalid_payload));
  };
  reject(3,
    "0"
    "10"
    "0000000"
    "0");
  reject(3,
    "0"
    "110"
    "000000001"
    "0");
  reject(2, "10");
  reject(2,
    "11"
    "111111"
    "000001"
    "11");
  reject(2,
    "11"
    "111110"
    "000001"
    "01");
  reject(2,
    "11"
    "111111"
    "000000"
    "0");
  reject(3,
    "11"
    "111111"
    "000000"
    "1"
    "0"
    "10"
    "0");
  reject(3,
    "11"
    "111111"
    "000000"
    "1"
    "0"
    "11"
    "111111"
    "000000"
    "1");
}

// NOLINTEND(readability-magic-numbers,cppcoreguidelines-avoid-magic-numbers)
