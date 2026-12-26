#include "archive_contract.hpp"
#include "error_test_utils.hpp"
#include "support/native_body.hpp"
#include <algorithm>
#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers.hpp>
#include <cstddef>
#include <cstdint>
#include <dacoexec/detail/lzw/codes.hpp>
#include <dacoexec/detail/lzw/dictionary.hpp>
#include <dacoexec/detail/lzw/input_dictionary.hpp>
#include <dacoexec/detail/lzw/input_frame.hpp>
#include <dacoexec/error.hpp>
#include <dacoexec/lzw.hpp>
#include <dacoexec/views.hpp>
#include <filesystem>
#include <fstream>
#include <ios>
#include <iterator>
#include <map>
#include <random>
#include <ranges>
#include <span>
#include <string>
#include <utility>
#include <vector>

namespace {
namespace payload = dacoexec::detail::lzw;
using bytes = std::vector<std::byte>;
using codes = std::vector<std::uint16_t>;
constexpr std::byte byte_a{ 'A' };
constexpr std::byte byte_b{ 'B' };
constexpr std::uint16_t code_a = 'A';
constexpr std::uint16_t code_b = 'B';
constexpr std::uint16_t first_index = 256;
constexpr std::uint16_t last_index = 4095;

auto trace(bytes const &plain) -> codes
{
  codes result;
  payload::parse(plain, [&](std::uint16_t code) -> void { result.push_back(code); });
  return result;
}

// Independent oracle storing the complete phrase strings, including literals.
auto reference_codes(bytes const &plain) -> codes
{
  std::map<std::string, std::uint16_t> phrases;
  for (std::uint16_t value = 0; value < first_index; ++value) {
    phrases.emplace(std::string(1, static_cast<char>(value)), value);
  }
  codes result;
  std::string prefix;
  for (auto value : plain) {
    auto const suffix = std::to_integer<char>(value);
    auto const candidate = prefix + suffix;
    if (phrases.contains(candidate)) {
      prefix = candidate;
    } else {
      result.push_back(phrases.at(prefix));
      if (phrases.size() <= last_index) { phrases.emplace(candidate, static_cast<std::uint16_t>(phrases.size())); }
      prefix = suffix;
    }
  }
  if (!prefix.empty()) { result.push_back(phrases.at(prefix)); }
  return result;
}

auto saturation_input() -> bytes
{
  constexpr std::size_t size = 32768;
  bytes plain(size);
  std::minstd_rand next;
  std::ranges::generate(plain, [&]() -> std::byte { return static_cast<std::byte>(next()); });
  return plain;
}
}// namespace

TEST_CASE("LZW emits the longest known phrase and restarts each parse with literals", "[lzw]")
{
  CHECK(trace({}).empty());
  CHECK(trace({ byte_a }) == codes{ code_a });
  CHECK(trace({ byte_a, byte_a, byte_a }) == codes{ code_a, first_index });
  CHECK(trace({ byte_a, byte_b, byte_a, byte_b, byte_a, byte_b, byte_a })
        == codes{ code_a, code_b, first_index, first_index + 2 });
  CHECK(trace({ byte_a, byte_b }) == codes{ code_a, code_b });
}

TEST_CASE("LZW matches a string dictionary long after saturation", "[lzw]")
{
  auto const plain = saturation_input();
  auto const expected = reference_codes(plain);
  REQUIRE(expected.size() > last_index);
  CHECK(trace(plain) == expected);
}

namespace {
// Pack the oracle's codes in pairs, independently of bit_writer.
auto pack(codes const &values) -> bytes
{
  constexpr auto nibble = 4U;
  constexpr auto octet = 8U;
  bytes body;
  for (std::size_t index = 0; index < values.size(); index += 2) {
    auto const first = static_cast<unsigned>(values.at(index));
    auto const odd = index + 1 == values.size();
    auto const second = odd ? 0U : static_cast<unsigned>(values.at(index + 1));
    body.push_back(static_cast<std::byte>(first >> nibble));
    body.push_back(static_cast<std::byte>((first << nibble) | (second >> octet)));
    if (!odd) { body.push_back(static_cast<std::byte>(second)); }
  }
  return body;
}

auto check_codes(bytes const &plain, bytes const &body) -> void
{
  CHECK(payload::encode_codes(plain) == body);
  CHECK(payload::decode_codes(body, plain.size()) == plain);
  CHECK(dacoexec::test::valid_body<payload::packed_body>(body, plain.size()) == plain);
}

auto rejects(bytes const &body, std::size_t size) -> void
{
  CHECK(dacoexec::test::invalid_body<payload::packed_body>(body, size));
  CHECK_THROWS_MATCHES(
    payload::decode_codes(body, size), dacoexec::exception, dacoexec::test::error_is(dacoexec::errc::invalid_payload));
}
}// namespace

TEST_CASE("LZW packs 12-bit codes MSB first, including next-index references", "[lzw]")
{
  constexpr std::byte padded_nibble{ 0x10 };
  constexpr std::byte joined_nibbles{ 0x11 };
  check_codes({}, {});
  check_codes({ byte_a }, { std::byte{ 0x04 }, padded_nibble });
  check_codes({ byte_a, byte_a, byte_a }, { std::byte{ 0x04 }, joined_nibbles, std::byte{} });
  check_codes(
    { byte_a, byte_b, byte_a, byte_b }, { std::byte{ 0x04 }, padded_nibble, byte_b, padded_nibble, std::byte{} });
  auto const plain = saturation_input();
  check_codes(plain, pack(reference_codes(plain)));
}

TEST_CASE("LZW rejects unavailable codes, excess output, short codes and nonzero or extra padding", "[lzw]")
{
  rejects({}, 1);
  rejects(pack({ first_index }), 1);
  rejects(pack({ last_index }), 1);
  rejects(pack({ code_a, first_index + 1 }), 3);
  rejects(pack({ code_a, first_index }), 2);
  rejects(pack({ code_a, code_b, first_index }), 3);
  rejects(pack({ code_a, code_b }), 1);
  rejects(pack({ code_a }), 2);
  auto odd = pack({ code_a });
  odd.back() |= std::byte{ 1 };
  rejects(odd, 1);
  odd.pop_back();
  rejects(odd, 1);
  auto even = pack({ code_a, code_b });
  even.pop_back();
  rejects(even, 2);
  auto extra = pack({ code_a, code_b });
  extra.push_back(std::byte{});
  rejects(extra, 2);
}

TEST_CASE("LZW expands a maximal chain and continues using code 4095 after saturation", "[lzw]")
{
  codes values{ code_a };
  for (auto index = first_index; index <= last_index; ++index) { values.push_back(index); }
  auto const depth = values.size();
  values.insert(values.end(), { last_index, last_index });
  auto const body = pack(values);
  auto const size = ((depth * (depth + 1)) / 2) + (2 * depth);
  CHECK(payload::decode_codes(body, size) == bytes(size, byte_a));
  CHECK(dacoexec::test::valid_body<payload::packed_body>(body, size) == bytes(size, byte_a));
  rejects(body, size - 1);
}

namespace {
auto fixture(char const *name) -> bytes
{
  std::ifstream file(std::filesystem::path(DACOEXEC_FIXTURE_DIR) / "lzw" / name, std::ios::binary);
  REQUIRE(file.is_open());
  std::vector<char> const data{ std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>() };
  auto const view = std::as_bytes(std::span(data));
  return { view.begin(), view.end() };
}
}// namespace

namespace {
namespace lzw = dacoexec::lzw;
namespace contract = dacoexec::test::archive;
constexpr std::size_t sample_size = 6;
}// namespace

TEST_CASE("DLW1 favors RAW on a tie and accepts a larger compressed body", "[lzw][archive]")
{
  constexpr std::size_t tie_size = 3;
  bytes const tie(tie_size, byte_a);
  CHECK(payload::encode_codes(tie).size() == tie.size());
  CHECK(lzw::compress(tie) == fixture("tie.dlw"));
  auto expanded = fixture("expanded.dlw");
  CHECK(lzw::decompress(expanded, { .max_frame_size_ = 2 }) == bytes{ byte_a });
  auto const header = std::span(expanded).first(contract::archive_header + contract::frame_header);
  CHECK_THROWS_MATCHES(lzw::decompress(header, { .max_frame_size_ = 1 }),
    dacoexec::exception,
    dacoexec::test::error_is(dacoexec::errc::output_limit_exceeded));
  expanded.at(contract::archive_header + contract::frame_header + 1) |= std::byte{ 1 };
  CHECK_THROWS_MATCHES(
    lzw::decompress(expanded), dacoexec::exception, dacoexec::test::error_is(dacoexec::errc::invalid_payload));
}

TEST_CASE("DLW1 rejects a reference to a preceding frame before publication", "[lzw][archive]")
{
  auto const frame = fixture("repeat.dlw");
  auto wire = frame;
  wire.resize(wire.size() - contract::frame_header);
  auto const second = wire.size();
  // The second frame tries to use entry 257 immediately after a literal.
  // Only 256 could legally be a forward reference at this point.
  wire.insert(wire.end(), frame.begin() + contract::archive_header, frame.end());
  wire.at(second + contract::frame_header + 2) = std::byte{ 1 };
  contract::span_sink sink;
  CHECK_THROWS_MATCHES(
    lzw::decompress_stream(wire, sink), dacoexec::exception, dacoexec::test::error_is(dacoexec::errc::invalid_payload));
  CHECK(sink.data_ == bytes(sample_size, byte_a));
  CHECK_THROWS_MATCHES(lzw::decompress(wire, { .max_output_bytes_ = sample_size }),
    dacoexec::exception,
    dacoexec::test::error_is(dacoexec::errc::output_limit_exceeded));
}

TEST_CASE("DLW1 follows the archive contract", "[lzw][archive]")
{
  namespace views = dacoexec::views;
  contract::check_contract(
    contract::facade{ .options_ = lzw::stream_options{},
      .limits_ = lzw::decode_options{},
      .compress_ = [](auto &source, auto options) -> auto { return lzw::compress(source, options); },
      .decompress_ = [](auto &source, auto options) -> auto { return lzw::decompress(source, options); },
      .compress_stream_ = [](auto &source, auto &&sink, auto options) -> auto {
        return lzw::compress_stream(source, sink, options);
      },
      .decompress_stream_ = [](auto &source, auto &&sink, auto options) -> auto {
        return lzw::decompress_stream(source, sink, options);
      },
      .encode_ = views::encode::lzw,
      .decode_ = views::decode::lzw },
    { .empty_ = fixture("empty.dlw"),
      .raw_ = fixture("raw.dlw"),
      .compressed_ = fixture("repeat.dlw"),
      .plain_ = bytes(sample_size, byte_a) });
}

TEST_CASE("DLW1 resets the dictionary at full block boundaries", "[lzw][archive]")
{
  for (auto size : { contract::default_block, contract::max_block }) {
    bytes const plain(size + 1, byte_a);
    contract::span_sink encoded;
    auto const stats = dacoexec::lzw::compress_stream(plain, encoded, { .block_size_ = size });
    CHECK(stats.frames_ == 2);
    CHECK(stats.input_bytes_ == plain.size());
    CHECK(stats.output_bytes_ == encoded.data_.size());
    REQUIRE(encoded.data_.size() > (2 * contract::frame_header) + 1);
    auto const last = encoded.data_.size() - (2 * contract::frame_header) - 1;
    CHECK(encoded.data_.at(last) == std::byte{ 0 });
    CHECK(dacoexec::lzw::decompress(encoded.data_) == plain);
  }
}

TEST_CASE("DLW1 views defer input and share a cursor across moves", "[lzw][archive][views]")
{
  namespace views = dacoexec::views;
  std::size_t reads = 0;
  auto const counted = std::views::transform([&](std::byte value) -> std::byte {
    ++reads;
    return value;
  });
  auto encoded = bytes(sample_size, byte_a) | counted | views::encode::lzw();
  auto cursor = encoded.begin();
  CHECK(reads == 0);
  CHECK(*cursor == std::byte{ 'D' });
  auto copy = cursor;
  auto owner = std::move(encoded);
  ++copy;
  CHECK(*cursor == std::byte{ 'L' });
  CHECK(*owner.begin() == std::byte{ 'L' });
  CHECK(reads == 0);
  auto decoded = fixture("repeat.dlw") | counted | views::decode::lzw();
  auto first = decoded.begin();
  CHECK(reads == 0);
  CHECK(*first == byte_a);
  auto moved = std::move(decoded);
  auto shared = first;
  std::ranges::advance(shared, sample_size - 1);
  CHECK(*first == byte_a);
  CHECK(*moved.begin() == byte_a);
  ++first;
  CHECK(shared == moved.end());
}

TEST_CASE("DLW1 checks exact EOF on demand and a failed view stays empty", "[lzw][archive][views]")
{
  namespace views = dacoexec::views;
  auto wire = fixture("repeat.dlw");
  wire.push_back(byte_a);
  auto decoded = wire | views::decode::lzw();
  auto cursor = decoded.begin();
  for (std::size_t index = 0; index < sample_size; ++index) {
    CHECK(*cursor == byte_a);
    ++cursor;
  }
  CHECK_THROWS_MATCHES(
    cursor == decoded.end(), dacoexec::exception, dacoexec::test::error_is(dacoexec::errc::invalid_archive));
  CHECK(decoded.begin() == decoded.end());

  auto throws = wire | std::views::transform([]([[maybe_unused]] std::byte value) -> std::byte {
    throw dacoexec::test::archive::source_failure{};
  });
  auto encoded = throws | views::encode::lzw();
  auto position = encoded.begin();
  std::ranges::advance(position, dacoexec::test::archive::archive_header);
  CHECK_THROWS_AS(*position, dacoexec::test::archive::source_failure);
  CHECK(encoded.begin() == encoded.end());
}

TEST_CASE("DLW1 dictionary expands the independent string parse across saturation", "[lzw]")
{
  constexpr std::uint64_t start = 168;
  auto const plain = saturation_input();
  auto const expected = reference_codes(plain);
  bytes scratch(plain.size());
  payload::input_dictionary table;
  std::size_t produced = 0;
  auto const rejected = table.expand(first_index, scratch, produced, start);
  REQUIRE(rejected.error_if());
  CHECK(rejected.error_if()->bit_offset_ == start);
  CHECK(produced == 0);
  for (auto code : expected) {
    if (!table.expand(code, scratch, produced, start).has_value()) { FAIL("Could not expand an oracle phrase"); }
  }
  CHECK(produced == plain.size());
  CHECK(scratch == plain);
  payload::input_dictionary forward;
  produced = 0;
  REQUIRE(forward.expand(code_a, scratch, produced, start).has_value());
  auto const overrun = forward.expand(first_index, std::span(scratch).first(2), produced, start + 12);
  REQUIRE(overrun.error_if());
  CHECK(overrun.error_if()->bit_offset_ == start + 12);
  CHECK(produced == 1);
  REQUIRE(forward.expand(first_index, scratch, produced, start + 12).has_value());
  CHECK(produced == 3);
  CHECK(scratch.at(1) == byte_a);
  CHECK(scratch.at(2) == byte_a);
}
