#include <catch2/catch_message.hpp>
#include <catch2/catch_test_macros.hpp>
#include <cstddef>
#include <cstdint>
#include <dacoexec/detail/bit/input.hpp>
#include <dacoexec/detail/bit/output.hpp>
#include <dacoexec/detail/timeseries/timestamp.hpp>
#include <dacoexec/detail/timeseries/value.hpp>
#include <dacoexec/errc.hpp>
#include <dacoexec/result.hpp>
#include <dacoexec/timeseries.hpp>
#include <filesystem>
#include <fstream>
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
using bytes = std::vector<std::byte>;
constexpr std::size_t sample_bound = 19;
constexpr auto maximum = std::numeric_limits<std::uint64_t>::max();

auto encode(samples const &points) -> bytes
{
  bytes output(points.size() * sample_bound);
  auto const encoded = ts::encode(points, output);
  REQUIRE(encoded.value_if());
  output.resize(*encoded.value_if());
  return output;
}

void reject_encode(samples const &points, errc code)
{
  bytes output(points.size() * sample_bound);
  auto const status = ts::encode(points, output);
  REQUIRE(status.error_if());
  CHECK(status.error_if()->code_ == code);
}

auto restore(std::span<std::byte const> wire, std::size_t count, ts::decode_options options = {}) -> samples
{
  samples out(count);
  REQUIRE(ts::decode(wire, count, out, options).has_value());
  return out;
}

void reject_decode(errc expected, std::span<std::byte const> wire, std::size_t count, ts::decode_options options = {})
{
  constexpr std::size_t sample_limit = 8;
  samples out(sample_limit);
  auto const status = ts::decode(wire, count, out, options);
  REQUIRE(status.error_if());
  CHECK(status.error_if()->code_ == expected);
  if (expected == errc::truncated_input) {
    CHECK(*status.error_if() == dacoexec::failure{ expected, dacoexec::field::input, wire.size() * 8 });
  }
}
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

TEST_CASE("Shared output spans report short final bytes", "[timeseries]")
{
  namespace bit = dacoexec::detail::bit;
  bytes wire(9);
  bit::bounded_output writer(wire);
  REQUIRE(writer.write_bit(true).has_value());
  REQUIRE(bit::write_low(writer, 0x4b4b4b4b4b4b4b4bULL, 64).has_value());
  CHECK(writer.remaining_bytes() == 1);
  auto const padding = writer.finish();
  REQUIRE(padding.value_if());
  CHECK(*padding.value_if() == 7);
  CHECK(wire.back() == std::byte{ 0x80 });
  wire.pop_back();
  CHECK(wire == bytes(8, std::byte{ 0xa5 }));
  bit::bounded_output short_writer(wire);
  REQUIRE(bit::write_low(short_writer, 0, 64).has_value());
  REQUIRE(short_writer.write_bit(true).has_value());
  auto const small = short_writer.finish();
  REQUIRE(small.error_if());
  CHECK(*small.error_if() == dacoexec::failure{ errc::capacity_exceeded, dacoexec::field::output });
  CHECK_FALSE(short_writer.finish().has_value());
}

TEST_CASE("Timestamp changes use shortest signed fields", "[timeseries]")
{
  for (auto const width : { 7U, 9U, 12U, 64U }) {
    auto const limit = std::uint64_t{ 1 } << (width - 1);
    for (auto const delta : { fields::change{ .magnitude_ = limit, .negative_ = true },
           fields::change{ .magnitude_ = limit - 1, .negative_ = false } }) {
      auto const prefix = 2U + (width > 7 ? 1U : 0U) + (width > 9 ? 1U : 0U);
      bytes encoded((width + prefix + 7) / 8);
      dacoexec::detail::bit::bounded_output bounded(encoded);
      REQUIRE(fields::write_change(bounded, delta).has_value());
      auto const closed = bounded.finish();
      REQUIRE(closed.value_if());
      CHECK((encoded.size() * 8) - *closed.value_if() == width + prefix);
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
    }
  }
  dacoexec::detail::bit::bounded_output writer({});
  for (auto change : { fields::change{ .magnitude_ = maximum, .negative_ = true },
         fields::change{ .magnitude_ = (maximum / 2) + 1, .negative_ = false } }) {
    auto const invalid = fields::write_change(writer, change);
    REQUIRE(invalid.error_if());
    CHECK(invalid.error_if()->code_ == errc::numeric_overflow);
  }
}

TEST_CASE("Value windows persist across unchanged samples and reuse contained XOR bits", "[timeseries]")
{
  // 0x90 opens bits 7..4, then 0x10 and 0x80 both fit that original window.
  std::vector<std::uint64_t> const words{ 0, 0x90, 0x90, 0x80, 0, maximum, 0 };
  constexpr unsigned size = 64 + 18 + 1 + 6 + 6 + 78 + 66;
  bytes wire((size + 7) / 8);
  dacoexec::detail::bit::bounded_output bounded(wire);
  fields::values emitting;
  for (auto bits : words) { REQUIRE(emitting.write(bounded, bits).has_value()); }
  auto const closed = bounded.finish();
  REQUIRE(closed.value_if());
  auto const padding = *closed.value_if();
  CHECK((wire.size() * 8) - padding == size);
  dacoexec::detail::bit::input cursor;
  REQUIRE(cursor.reset(wire, (wire.size() * 8) - padding).has_value());
  fields::values checked;
  for (auto bits : words) {
    auto const value = checked.read(cursor);
    REQUIRE(value.value_if());
    CHECK(*value.value_if() == bits);
  }
  CHECK(cursor.remaining_bits() == 0);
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
    bytes exact(expected.size());
    auto const written = ts::encode(points, exact);
    REQUIRE(written.value_if());
    CHECK(*written.value_if() == expected.size());
    CHECK(exact == expected);
    if (!exact.empty()) {
      auto const small = ts::encode(points, std::span(exact).subspan(1));
      REQUIRE(small.error_if());
      CHECK(*small.error_if() == dacoexec::failure{ errc::capacity_exceeded, dacoexec::field::output });
    }
    CHECK(encode(points) == expected);
    CHECK(restore(expected, count) == points);
    if (count <= 7) {
      for (std::size_t cut = 0; cut < expected.size(); ++cut) {
        reject_decode(errc::truncated_input, std::span(expected).first(cut), count);
      }
    }
  }
  CHECK(cases == 88);
}

TEST_CASE("Blocks require exact extent, zero alignment and bounded sample counts", "[timeseries]")
{
  CHECK(encode({}).empty());
  CHECK(restore({}, 0, { 0, 0 }).empty());
  reject_decode(errc::invalid_payload, bytes(1), 0);
  samples const points(2, ts::sample{});
  auto wire = encode(points);
  samples short_output(1);
  auto const short_status = ts::decode(wire, 2, short_output);
  REQUIRE(short_status.error_if());
  CHECK(*short_status.error_if() == dacoexec::failure{ errc::capacity_exceeded, dacoexec::field::output });
  CHECK(wire == bytes(25));
  CHECK(restore(wire, 2, { .max_input_bytes_ = 25, .max_samples_ = 2 }) == points);
  CHECK(restore(wire, 2, { .max_input_bytes_ = 26, .max_samples_ = 3 }) == points);
  reject_decode(errc::capacity_exceeded, wire, 2, { .max_input_bytes_ = 24, .max_samples_ = 2 });
  reject_decode(errc::output_limit_exceeded, wire, 2, { .max_input_bytes_ = 25, .max_samples_ = 1 });
  reject_decode(errc::output_limit_exceeded, wire, 2, { .max_input_bytes_ = 25, .max_samples_ = 0 });
  reject_decode(errc::output_limit_exceeded, wire, ts::default_sample_count + 1);
  constexpr auto huge = std::numeric_limits<std::size_t>::max();
  reject_decode(errc::numeric_overflow, {}, huge, { .max_input_bytes_ = 0, .max_samples_ = huge });
  wire.back() = std::byte{ 1 };
  reject_decode(errc::invalid_payload, wire, 2);
  wire.back() = std::byte{ 0 };
  wire.emplace_back();
  reject_decode(errc::invalid_payload, wire, 2);
  samples const constant(ts::default_sample_count, ts::sample{});
  CHECK(restore(encode(constant), constant.size()) == constant);
}

TEST_CASE("Timestamp arithmetic rejects backwards ticks and unrepresentable changes", "[timeseries]")
{
  reject_encode(
    samples{ { .timestamp_ = 1, .value_bits_ = 0 }, { .timestamp_ = 0, .value_bits_ = 0 } }, errc::invalid_argument);
  reject_encode(samples{ { .timestamp_ = 0, .value_bits_ = 0 },
                  { .timestamp_ = 0, .value_bits_ = 0 },
                  { .timestamp_ = (maximum / 2) + 1, .value_bits_ = 0 } },
    errc::numeric_overflow);
  reject_encode(samples{ { .timestamp_ = 0, .value_bits_ = 0 },
                  { .timestamp_ = maximum, .value_bits_ = 0 },
                  { .timestamp_ = maximum, .value_bits_ = 0 } },
    errc::numeric_overflow);
  auto wire = encode(samples{ {}, { .timestamp_ = maximum, .value_bits_ = 0 } });
  wire.front() = std::byte{ 1 };
  reject_decode(errc::numeric_overflow, wire, 2);
  wire.front() = std::byte{ 0 };
  reject_decode(errc::numeric_overflow, wire, 3);
  // After unchanged value, 10 and signed +1 overflow the previous interval.
  wire.back() = std::byte{ 0x40 };
  wire.push_back(std::byte{ 0x40 });
  reject_decode(errc::numeric_overflow, wire, 3);
  // The same layout with a zero interval and signed -1 would go backwards.
  wire = bytes(24);
  wire.push_back(std::byte{ 0x5f });
  wire.push_back(std::byte{ 0xc0 });
  reject_decode(errc::numeric_overflow, wire, 3);
}

TEST_CASE("Nonminimal changes and redundant windows are malformed", "[timeseries]")
{
  auto const reject = [](std::size_t count, std::string_view suffix) -> void {
    bytes wire(24 + ((suffix.size() + 7) / 8));
    dacoexec::detail::bit::bounded_output writer(std::span{ wire }.subspan(24));
    for (auto bit : suffix) { REQUIRE(writer.write_bit(bit == '1').has_value()); }
    REQUIRE(writer.finish().has_value());
    reject_decode(errc::invalid_payload, wire, count);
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
