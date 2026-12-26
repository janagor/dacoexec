#include "archive_contract.hpp"
#include "error_test_utils.hpp"
#include "support/native_body.hpp"
#include <array>
#include <bit>
#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers.hpp>
#include <cstddef>
#include <cstdint>
#include <dacoexec/detail/codec/frame_header.hpp>
#include <dacoexec/detail/lz78/dictionary.hpp>
#include <dacoexec/detail/lz78/input_dictionary.hpp>
#include <dacoexec/detail/lz78/input_frame.hpp>
#include <dacoexec/detail/lz78/pairs.hpp>
#include <dacoexec/error.hpp>
#include <dacoexec/lz78.hpp>
#include <dacoexec/views.hpp>
#include <filesystem>
#include <fstream>
#include <ios>
#include <iterator>
#include <optional>
#include <ranges>
#include <span>
#include <utility>
#include <vector>

namespace {
namespace payload = dacoexec::detail::lz78;
using bytes = std::vector<std::byte>;
using pairs = std::vector<std::pair<std::uint16_t, std::byte>>;
constexpr std::byte byte_a{ 'A' };
constexpr std::byte byte_b{ 'B' };
}// namespace

TEST_CASE("LZ78 greedily extends the longest prefix and leaves a known tail", "[lz78]")
{
  pairs trace;
  auto const emit = [&](std::uint16_t prefix, std::byte suffix) -> void { trace.emplace_back(prefix, suffix); };
  CHECK(payload::parse({}, emit) == 0);
  CHECK(trace.empty());
  CHECK(payload::parse(bytes{ byte_a, byte_b, byte_a }, emit) == 1);
  CHECK(trace == pairs{ { 0, byte_a }, { 0, byte_b } });
  trace.clear();
  // A | AB | ABA | AB
  CHECK(payload::parse(bytes{ byte_a, byte_a, byte_b, byte_a, byte_b, byte_a, byte_a, byte_b }, emit) == 2);
  CHECK(trace == pairs{ { 0, byte_a }, { 1, byte_b }, { 2, byte_a } });
  trace.clear();
  CHECK(payload::parse(bytes{ byte_a, byte_a, byte_b }, emit) == 0);
  CHECK(trace == pairs{ { 0, byte_a }, { 1, byte_b } });
}

TEST_CASE("LZ78 resets immediately on insertion 65535 and reassigns index one", "[lz78]")
{
  payload::dictionary phrases;
  for (std::uint16_t parent = 0; parent < payload::last_index - 1; ++parent) {
    if (phrases.extend(parent, byte_a) != 0) { FAIL("Unexpected existing phrase"); }
  }
  CHECK(phrases.extend(0, byte_a) == 1);
  CHECK(phrases.extend(payload::last_index - 2, byte_a) == payload::last_index - 1);
  CHECK(phrases.extend(payload::last_index - 1, byte_a) == 0);
  CHECK(phrases.empty());
  CHECK(phrases.extend(0, byte_a) == 0);
  CHECK(phrases.extend(0, byte_a) == 1);
}

namespace {
constexpr std::byte zero{};
constexpr std::byte one{ 1 };
constexpr std::byte two{ 2 };

auto check_pairs(bytes const &plain, bytes const &body) -> void
{
  CHECK(payload::encode_pairs(plain) == body);
  CHECK(payload::decode_pairs(body, plain.size()) == plain);
  CHECK(dacoexec::test::valid_body<payload::packed_body>(body, plain.size()) == plain);
}

auto rejects(bytes const &body, std::size_t size) -> void
{
  CHECK(dacoexec::test::invalid_body<payload::packed_body>(body, size));
  CHECK_THROWS_MATCHES(
    payload::decode_pairs(body, size), dacoexec::exception, dacoexec::test::error_is(dacoexec::errc::invalid_payload));
}
}// namespace

TEST_CASE("LZ78 stores three-byte pairs and an optional final index", "[lz78]")
{
  check_pairs({}, {});
  check_pairs({ zero }, { zero, zero, zero });
  check_pairs({ byte_a, byte_b, byte_a }, { zero, zero, byte_a, zero, zero, byte_b, one, zero });
  check_pairs({ byte_a, byte_a, byte_b }, { zero, zero, byte_a, one, zero, byte_b });
  check_pairs({ byte_a, byte_a, byte_b, byte_a, byte_b }, { zero, zero, byte_a, one, zero, byte_b, two, zero });
}

TEST_CASE("LZ78 rejects incomplete, duplicate, unknown and oversized phrases", "[lz78]")
{
  rejects({}, 1);
  rejects({ zero }, 1);
  rejects({ zero, zero, byte_a, one }, 2);
  rejects({ zero, zero, byte_a, zero, zero }, 1);
  rejects({ zero, zero, byte_a, two, zero }, 2);
  rejects({ one, zero, byte_a }, 1);
  rejects({ zero, zero, byte_a, two, zero, byte_b }, 3);
  rejects({ zero, zero, byte_a, zero, zero, byte_a }, 2);
  constexpr std::size_t repeated_size = 5;
  rejects({ zero, zero, byte_a, one, zero, byte_b, one, zero, byte_b }, repeated_size);
  rejects({ zero, zero, byte_a, one, zero, byte_b }, 2);
  rejects({ zero, zero, byte_a, one, zero }, 1);
  rejects({ zero, zero, byte_a }, 2);
  rejects({ zero, zero, byte_a, zero, zero, byte_b }, 1);
}

TEST_CASE("LZ78 expands long chains iteratively and checks the final prefix length", "[lz78]")
{
  constexpr std::size_t depth = 4097;
  constexpr std::size_t byte_bits = 8;
  bytes body;
  for (std::size_t parent = 0; parent < depth; ++parent) {
    body.insert(body.end(), { static_cast<std::byte>(parent), static_cast<std::byte>(parent >> byte_bits), byte_a });
  }
  body.insert(body.end(),
    { static_cast<std::byte>(static_cast<std::uint8_t>(depth)), static_cast<std::byte>(depth >> byte_bits) });
  auto const size = ((depth * (depth + 1)) / 2) + depth;
  check_pairs(bytes(size, byte_a), body);
  rejects(body, size - 1);
}

namespace {
constexpr std::size_t reset_at = 65535;
constexpr std::size_t byte_bits = 8;

// A two-way trie for traces over {A, B}. The root is node 0.
auto reference_pairs(bytes const &plain) -> bytes
{
  std::vector<std::array<std::size_t, 2>> trie(1);
  bytes result;
  auto const write_index = [&](std::size_t index) -> void {
    result.push_back(static_cast<std::byte>(index));
    result.push_back(static_cast<std::byte>(index >> byte_bits));
  };
  std::size_t node = 0;
  for (auto value : plain) {
    auto &child = trie.at(node).at(value == byte_a ? 0U : 1U);
    if (child != 0) {
      node = child;
      continue;
    }
    write_index(node);
    result.push_back(value);
    child = trie.size();
    trie.emplace_back();
    node = 0;
    if (trie.size() > reset_at) {
      trie.clear();
      trie.emplace_back();
    }
  }
  if (node != 0) { write_index(node); }
  return result;
}
}// namespace

TEST_CASE("LZ78 trace matches a binary trie across reset and rejects stale indices", "[lz78]")
{
  // Enumerate all binary words of lengths 1 through 15 in breadth-first order.
  bytes plain;
  for (std::size_t word = 2; word <= reset_at; ++word) {
    for (auto bit = std::bit_floor(word) >> 1U; bit != 0; bit >>= 1U) {
      plain.push_back((word & bit) == 0 ? byte_a : byte_b);
    }
  }
  auto const check_trace = [&](std::size_t count) -> bytes {
    auto const expected = reference_pairs(plain);
    CHECK(expected.size() == count * 3);
    check_pairs(plain, expected);
    return expected;
  };
  static_cast<void>(check_trace(reset_at - 1));
  constexpr std::size_t depth = 16;
  plain.insert(plain.end(), depth, byte_a);
  auto stale = check_trace(reset_at);
  stale.insert(stale.end(), { one, zero });
  rejects(stale, plain.size() + 1);
  stale.push_back(byte_b);
  rejects(stale, plain.size() + 2);

  plain.push_back(byte_a);
  auto fresh = check_trace(reset_at + 1);
  fresh.insert(fresh.end(), { two, zero });
  rejects(fresh, plain.size() + 1);
  plain.push_back(byte_a);
  auto const body = reference_pairs(plain);
  check_pairs(plain, body);
  auto const archive = dacoexec::lz78::compress(plain);
  CHECK(archive.at(dacoexec::test::archive::archive_header) == one);
  CHECK(dacoexec::lz78::decompress(archive) == plain);
}

namespace {
auto fixture(char const *name) -> bytes
{
  std::ifstream file(std::filesystem::path(DACOEXEC_FIXTURE_DIR) / "lz78" / name, std::ios::binary);
  REQUIRE(file.is_open());
  std::vector<char> const data{ std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>() };
  auto const view = std::as_bytes(std::span(data));
  return { view.begin(), view.end() };
}
}// namespace

namespace {
namespace lz78 = dacoexec::lz78;
namespace contract = dacoexec::test::archive;
constexpr std::size_t sample_size = 18;
}// namespace

TEST_CASE("D781 favors RAW on a tie and accepts a larger compressed body", "[lz78][archive]")
{
  constexpr std::size_t tie_size = 15;
  bytes const tie(tie_size, byte_a);
  CHECK(payload::encode_pairs(tie).size() == tie.size());
  CHECK(lz78::compress(tie) == fixture("tie.d78"));
  auto const expanded = fixture("expanded.d78");
  CHECK(lz78::decompress(expanded, { .max_frame_size_ = 3 }) == bytes{ byte_a });
  auto const header = std::span(expanded).first(contract::archive_header + contract::frame_header);
  CHECK_THROWS_MATCHES(lz78::decompress(header, { .max_frame_size_ = 2 }),
    dacoexec::exception,
    dacoexec::test::error_is(dacoexec::errc::output_limit_exceeded));
}

TEST_CASE("D781 rejects a reference to a preceding frame before publication", "[lz78][archive]")
{
  auto const frame = fixture("repeat.d78");
  auto wire = frame;
  wire.resize(wire.size() - contract::frame_header);
  auto const second = wire.size();
  // Index one would yield A if the preceding dictionary were still visible.
  auto const expanded = fixture("expanded.d78");
  wire.insert(wire.end(),
    expanded.begin() + contract::archive_header,
    expanded.begin() + contract::archive_header + contract::frame_header);
  wire.at(second + dacoexec::detail::codec::payload_field_offset) = two;
  wire.insert(wire.end(), { one, zero });
  wire.insert(wire.end(), frame.end() - contract::frame_header, frame.end());
  contract::span_sink sink;
  CHECK_THROWS_MATCHES(lz78::decompress_stream(wire, sink),
    dacoexec::exception,
    dacoexec::test::error_is(dacoexec::errc::invalid_payload));
  CHECK(sink.data_ == bytes(sample_size, byte_a));
  CHECK_THROWS_MATCHES(lz78::decompress(wire, { .max_output_bytes_ = sample_size }),
    dacoexec::exception,
    dacoexec::test::error_is(dacoexec::errc::output_limit_exceeded));
}

TEST_CASE("D781 follows the archive contract", "[lz78][archive]")
{
  namespace views = dacoexec::views;
  contract::check_contract(
    contract::facade{ .options_ = lz78::stream_options{},
      .limits_ = lz78::decode_options{},
      .compress_ = [](auto &source, auto options) -> auto { return lz78::compress(source, options); },
      .decompress_ = [](auto &source, auto options) -> auto { return lz78::decompress(source, options); },
      .compress_stream_ = [](auto &source, auto &&sink, auto options) -> auto {
        return lz78::compress_stream(source, sink, options);
      },
      .decompress_stream_ = [](auto &source, auto &&sink, auto options) -> auto {
        return lz78::decompress_stream(source, sink, options);
      },
      .encode_ = views::encode::lz78,
      .decode_ = views::decode::lz78 },
    { .empty_ = fixture("empty.d78"),
      .raw_ = fixture("raw.d78"),
      .compressed_ = fixture("repeat.d78"),
      .plain_ = bytes(sample_size, byte_a) });
}

TEST_CASE("D781 resets the dictionary at full block boundaries", "[lz78][archive]")
{
  for (auto size : { contract::default_block, contract::max_block }) {
    bytes const plain(size + 1, byte_a);
    contract::span_sink encoded;
    auto const stats = dacoexec::lz78::compress_stream(plain, encoded, { .block_size_ = size });
    CHECK(stats.frames_ == 2);
    CHECK(stats.input_bytes_ == plain.size());
    CHECK(stats.output_bytes_ == encoded.data_.size());
    REQUIRE(encoded.data_.size() > (2 * contract::frame_header) + 1);
    auto const last = encoded.data_.size() - (2 * contract::frame_header) - 1;
    CHECK(encoded.data_.at(last) == std::byte{ 0 });
    CHECK(dacoexec::lz78::decompress(encoded.data_) == plain);
  }
}

TEST_CASE("D781 views defer input and share a cursor across moves", "[lz78][archive][views]")
{
  namespace views = dacoexec::views;
  std::size_t reads = 0;
  auto const counted = std::views::transform([&](std::byte value) -> std::byte {
    ++reads;
    return value;
  });
  auto encoded = bytes(sample_size, byte_a) | counted | views::encode::lz78();
  auto cursor = encoded.begin();
  CHECK(reads == 0);
  CHECK(*cursor == std::byte{ 'D' });
  auto copy = cursor;
  auto owner = std::move(encoded);
  ++copy;
  CHECK(*cursor == std::byte{ '7' });
  CHECK(*owner.begin() == std::byte{ '7' });
  CHECK(reads == 0);
  auto decoded = fixture("repeat.d78") | counted | views::decode::lz78();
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

TEST_CASE("D781 checks exact EOF on demand and a failed view stays empty", "[lz78][archive][views]")
{
  namespace views = dacoexec::views;
  auto wire = fixture("repeat.d78");
  wire.push_back(byte_a);
  auto decoded = wire | views::decode::lz78();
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
  auto encoded = throws | views::encode::lz78();
  auto position = encoded.begin();
  std::ranges::advance(position, dacoexec::test::archive::archive_header);
  CHECK_THROWS_AS(*position, dacoexec::test::archive::source_failure);
  CHECK(encoded.begin() == encoded.end());
}

TEST_CASE("D781 indexes complete plaintext slices and rejects duplicates and illegal tails", "[lz78]")
{
  payload::input_dictionary table;
  bytes plain;
  constexpr std::size_t capacity = 1024;
  constexpr std::uint64_t position = 168;
  constexpr auto suffix_bit = position + 16;
  // All 256 edges from the root, followed by a two-byte phrase.
  for (unsigned i = 0; i < 256; ++i) {
    auto const value = static_cast<std::byte>(i);
    auto const first = table.prepare(0, value, plain, capacity - plain.size(), position);
    REQUIRE(first.has_value());
    CHECK(first.value_if()->count_ == 0);
    plain.push_back(value);
  }
  for (auto value : plain) {
    auto const duplicate = table.prepare(0, value, plain, capacity - plain.size(), position);
    REQUIRE(duplicate.error_if());
    CHECK(duplicate.error_if()->bit_offset_ == suffix_bit);
  }
  auto const pair = table.prepare(1, byte_a, plain, 2, position);
  REQUIRE(pair.has_value());
  REQUIRE(pair.value_if()->start_ == 0);
  CHECK(pair.value_if()->count_ == 1);
  plain.insert(plain.end(), { zero, byte_a });
  constexpr auto index = 257;
  auto const terminal = table.prepare(index, std::nullopt, plain, 2, position);
  REQUIRE(terminal.has_value());
  CHECK(terminal.value_if()->start_ == 256);
  CHECK(terminal.value_if()->count_ == 2);
  CHECK_FALSE(table.prepare(index, std::nullopt, plain, 1, position).has_value());
  CHECK_FALSE(table.prepare(index + 1, std::nullopt, plain, 2, position).has_value());
  CHECK_FALSE(table.prepare(0, std::nullopt, plain, 1, position).has_value());
}
