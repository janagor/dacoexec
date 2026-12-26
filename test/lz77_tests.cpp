#include "archive_contract.hpp"
#include "error_test_utils.hpp"
#include "support/native_body.hpp"
#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers.hpp>
#include <cstddef>
#include <cstdint>
#include <dacoexec/detail/codec/frame_header.hpp>
#include <dacoexec/detail/lz77/checked_match.hpp>
#include <dacoexec/detail/lz77/history.hpp>
#include <dacoexec/detail/lz77/input_frame.hpp>
#include <dacoexec/detail/lz77/matcher.hpp>
#include <dacoexec/detail/lz77/tokens.hpp>
#include <dacoexec/errc.hpp>
#include <dacoexec/error.hpp>
#include <dacoexec/lz77.hpp>
#include <dacoexec/views.hpp>
#include <filesystem>
#include <fstream>
#include <ios>
#include <iterator>
#include <random>
#include <ranges>
#include <span>
#include <utility>
#include <vector>

namespace {
using bytes = std::vector<std::byte>;
using dacoexec::detail::lz77::token;
using tokens = std::vector<token>;
constexpr std::byte byte_a{ 'A' };
constexpr std::byte byte_b{ 'B' };
constexpr std::size_t window = 32768;
constexpr std::size_t longest = 258;
constexpr std::size_t budget = 64;
constexpr std::byte high_bit{ 0x80 };
constexpr std::byte max_length_code{ 0xff };

auto parse(bytes const &plain, bytes const &history = {}) -> tokens
{
  tokens result;
  dacoexec::detail::lz77::matcher(plain, history).parse([&](token const &next) -> void { result.push_back(next); });
  return result;
}

// Scan every distance, counting only candidates with a full three-byte prefix.
auto exhaustive(bytes const &plain, bytes history) -> tokens
{
  auto position = history.size();
  history.insert(history.end(), plain.begin(), plain.end());
  tokens result;
  while (position < history.size()) {
    token best{ .literal_ = history.at(position) };
    std::size_t candidates = 0;
    for (std::size_t distance = 1; distance <= position && distance <= window && candidates < budget; ++distance) {
      std::size_t length = 0;
      while (length < longest && length < history.size() - position
             && history.at(position + length) == history.at(position + length - distance)) {
        ++length;
      }
      if (length >= 3) {
        ++candidates;
        if (length > best.length_) { best = { .length_ = length, .distance_ = distance }; }
      }
    }
    result.push_back(best);
    position += best.length_;
  }
  return result;
}
}// namespace

TEST_CASE("LZ77 greedy parses agree with exhaustive search including skipped positions", "[lz77]")
{
  std::mt19937 random;
  constexpr std::size_t trials = 128;
  for (std::size_t trial = 0; trial < trials; ++trial) {
    auto const generate = [&](std::size_t size) -> bytes {
      bytes result(size);
      for (auto &value : result) { value = static_cast<std::byte>(random() % (1 + (trial % 4))); }
      return result;
    };
    auto const history = generate(trial / 2);
    auto const plain = generate(trial);
    CHECK(parse(plain, history) == exhaustive(plain, history));
  }
}

TEST_CASE("LZ77 retains the nearest eligible prefix and supports overlap across blocks", "[lz77]")
{
  CHECK(parse(bytes(longest + 1, byte_a)) == tokens{ { .literal_ = byte_a }, { .length_ = longest, .distance_ = 1 } });
  CHECK(parse(bytes(longest, byte_a), { byte_a }) == tokens{ { .length_ = longest, .distance_ = 1 } });
  bytes history(window, byte_b);
  history.front() = byte_a;
  bytes const target{ byte_a, byte_b, byte_b };
  CHECK(parse(target, history) == tokens{ { .length_ = 3, .distance_ = window } });
  history.push_back(byte_b);
  CHECK(parse(target, history) == exhaustive(target, history));
  history.front() = byte_b;
  history.at(1) = byte_a;
  CHECK(parse(target, history) == tokens{ { .length_ = 3, .distance_ = window } });
}

TEST_CASE("LZ77 searches exactly the newest 64 matching prefixes", "[lz77]")
{
  bytes const target{ byte_a, byte_a, byte_a, byte_b };
  auto history = target;
  for (std::size_t count = 1; count < budget; ++count) {
    history.insert(history.end(), { byte_a, byte_a, byte_a, std::byte{} });
  }
  CHECK(parse(target, history) == tokens{ { .length_ = target.size(), .distance_ = history.size() } });
  history.insert(history.end(), { byte_a, byte_a, byte_a, std::byte{} });
  CHECK(parse(target, history) == tokens{ { .length_ = 3, .distance_ = 4 }, { .literal_ = byte_b } });
}

namespace {
using dacoexec::detail::lz77::decode_tokens;
using dacoexec::detail::lz77::encode_tokens;

auto check_tokens(bytes const &plain, bytes const &body) -> void
{
  CHECK(encode_tokens(plain) == body);
  CHECK(decode_tokens(body, plain.size()) == plain);
  CHECK(dacoexec::test::valid_body<dacoexec::detail::lz77::packed_body>(body, plain.size()) == plain);
}
}// namespace

TEST_CASE("LZ77 token flags pack low bits first and reset after eight tokens", "[lz77]")
{
  check_tokens({}, {});
  check_tokens({ byte_a }, { std::byte{}, byte_a });
  check_tokens(bytes(longest + 1, byte_a), { std::byte{ 2 }, byte_a, std::byte{ 1 }, std::byte{}, max_length_code });
  // Seven literals, a length-three match at bit 7 and another match at bit 0.
  bytes const prefix{
    byte_a, byte_b, std::byte{ 'C' }, std::byte{ 'D' }, std::byte{ 'E' }, std::byte{ 'F' }, std::byte{ 'G' }
  };
  auto plain = prefix;
  plain.insert(plain.end(), { byte_a, byte_b, std::byte{ 'C' }, byte_a, byte_b, std::byte{ 'C' } });
  bytes body{ high_bit };
  body.insert(body.end(), prefix.begin(), prefix.end());
  body.insert(body.end(),
    { static_cast<std::byte>(prefix.size()),
      std::byte{},
      std::byte{},
      std::byte{ 1 },
      std::byte{ 3 },
      std::byte{},
      std::byte{} });
  check_tokens(plain, body);
}

TEST_CASE("LZ77 history wraps on long and overlapping copies", "[lz77]")
{
  dacoexec::detail::lz77::history ring;
  ring.push(byte_a);
  for (std::size_t i = 1; i < window; ++i) { ring.push(byte_b); }
  bytes plain;
  auto const emit = [&](std::byte value) -> void { plain.push_back(value); };
  ring.copy(window, 3, 3, emit);
  CHECK(plain == bytes{ byte_a, byte_b, byte_b });
  for (std::size_t i = 3; i < window - 3; ++i) { ring.push(byte_b); }
  ring.push(byte_a);
  ring.push(byte_b);
  plain.clear();
  ring.copy(2, longest, longest, emit);
  bytes expected;
  for (std::size_t i = 0; i < longest; i += 2) { expected.insert(expected.end(), { byte_a, byte_b }); }
  CHECK(plain == expected);
  auto const rejects = [&](std::size_t distance, std::size_t remaining) -> void {
    CHECK_THROWS_MATCHES(ring.copy(distance, longest, remaining, emit),
      dacoexec::exception,
      dacoexec::test::error_is(dacoexec::errc::invalid_payload));
    CHECK(plain == expected);
  };
  rejects(0, longest);
  rejects(window + 1, longest);
  rejects(1, longest - 1);
}

TEST_CASE("LZ77 serializes distance 32768 little endian and forgets older matches", "[lz77]")
{
  bytes plain(window, byte_b);
  plain.front() = byte_a;
  plain.insert(plain.end(), { byte_a, byte_b, byte_b });
  auto const body = encode_tokens(plain);
  REQUIRE(body.size() >= 3);
  CHECK(body.at(body.size() - 3) == std::byte{});
  CHECK(body.at(body.size() - 2) == high_bit);
  CHECK(body.back() == std::byte{});
  CHECK(decode_tokens(body, plain.size()) == plain);
  CHECK(dacoexec::test::valid_body<dacoexec::detail::lz77::packed_body>(body, plain.size()) == plain);
  plain.insert(plain.begin() + 1, byte_b);
  CHECK(decode_tokens(encode_tokens(plain), plain.size()) == plain);
}

TEST_CASE("LZ77 rejects short groups, invalid matches, unused flags and trailing input", "[lz77]")
{
  auto const rejects = [](bytes const &body, std::size_t size) -> void {
    CHECK(dacoexec::test::invalid_body<dacoexec::detail::lz77::packed_body>(body, size));
    CHECK_THROWS_MATCHES(
      decode_tokens(body, size), dacoexec::exception, dacoexec::test::error_is(dacoexec::errc::invalid_payload));
  };
  constexpr std::byte match{ 2 };
  constexpr std::byte one{ 1 };
  constexpr std::byte zero{};
  rejects({}, 1);
  rejects({ zero }, 1);
  rejects({ zero, byte_a }, 2);
  rejects({ match, byte_a }, 4);
  rejects({ match, byte_a, one }, 4);
  rejects({ match, byte_a, one, zero }, 4);
  rejects({ match, byte_a, zero, zero, zero }, 4);
  rejects({ match, byte_a, match, zero, zero }, 4);
  rejects({ match, byte_a, one, high_bit, zero }, 4);
  rejects({ match, byte_a, one, zero, one }, 4);
  rejects({ match, byte_a }, 1);
  rejects({ high_bit | match, byte_a, one, zero, zero }, 4);
  rejects({ zero, byte_a, zero }, 1);
}

namespace {
auto fixture(char const *name) -> bytes
{
  std::ifstream file(std::filesystem::path(DACOEXEC_FIXTURE_DIR) / "lz77" / name, std::ios::binary);
  REQUIRE(file.is_open());
  std::vector<char> const data{ std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>() };
  auto const view = std::as_bytes(std::span(data));
  return { view.begin(), view.end() };
}
}// namespace

namespace {
namespace lz77 = dacoexec::lz77;
namespace contract = dacoexec::test::archive;
constexpr std::size_t sample_size = 6;
}// namespace

TEST_CASE("D771 favors RAW on a tie and accepts a larger compressed body", "[lz77][archive]")
{
  bytes tie(sample_size, byte_a);
  tie.back() = byte_b;
  check_tokens(tie, { std::byte{ 2 }, byte_a, std::byte{ 1 }, std::byte{}, std::byte{ 1 }, byte_b });
  CHECK(lz77::compress(tie) == fixture("tie.d77"));
  auto const expanded = fixture("expanded.d77");
  CHECK(lz77::decompress(expanded, { .max_frame_size_ = 2 }) == bytes{ byte_a });
  auto const header = std::span(expanded).first(contract::archive_header + contract::frame_header);
  CHECK_THROWS_MATCHES(lz77::decompress(header, { .max_frame_size_ = 1 }),
    dacoexec::exception,
    dacoexec::test::error_is(dacoexec::errc::output_limit_exceeded));
}

TEST_CASE("D771 rejects a reference to a preceding frame before publication", "[lz77][archive]")
{
  auto const frame = fixture("repeat.d77");
  auto wire = frame;
  wire.resize(wire.size() - contract::frame_header);
  auto const second = wire.size();
  // Frame two has the same plaintext and CRC, but starts with a match at distance one.
  wire.insert(wire.end(),
    frame.begin() + contract::archive_header,
    frame.begin() + contract::archive_header + contract::frame_header);
  wire.at(second + dacoexec::detail::codec::payload_field_offset) = std::byte{ 4 };
  wire.insert(wire.end(), { std::byte{ 1 }, std::byte{ 1 }, std::byte{}, std::byte{ 3 } });
  wire.insert(wire.end(), frame.end() - contract::frame_header, frame.end());
  contract::span_sink sink;
  CHECK_THROWS_MATCHES(lz77::decompress_stream(wire, sink),
    dacoexec::exception,
    dacoexec::test::error_is(dacoexec::errc::invalid_payload));
  CHECK(sink.data_ == bytes(sample_size, byte_a));
  CHECK_THROWS_MATCHES(lz77::decompress(wire, { .max_output_bytes_ = sample_size }),
    dacoexec::exception,
    dacoexec::test::error_is(dacoexec::errc::output_limit_exceeded));
}

TEST_CASE("D771 follows the archive contract", "[lz77][archive]")
{
  namespace views = dacoexec::views;
  contract::check_contract(
    contract::facade{ .options_ = lz77::stream_options{},
      .limits_ = lz77::decode_options{},
      .compress_ = [](auto &source, auto options) -> auto { return lz77::compress(source, options); },
      .decompress_ = [](auto &source, auto options) -> auto { return lz77::decompress(source, options); },
      .compress_stream_ = [](auto &source, auto &&sink, auto options) -> auto {
        return lz77::compress_stream(source, sink, options);
      },
      .decompress_stream_ = [](auto &source, auto &&sink, auto options) -> auto {
        return lz77::decompress_stream(source, sink, options);
      },
      .encode_ = views::encode::lz77,
      .decode_ = views::decode::lz77 },
    { .empty_ = fixture("empty.d77"),
      .raw_ = fixture("raw.d77"),
      .compressed_ = fixture("repeat.d77"),
      .plain_ = bytes(sample_size, byte_a) });
}

TEST_CASE("D771 resets history at full block boundaries", "[lz77][archive]")
{
  for (auto size : { contract::default_block, contract::max_block }) {
    bytes const plain(size + 1, byte_a);
    contract::span_sink encoded;
    auto const stats = dacoexec::lz77::compress_stream(plain, encoded, { .block_size_ = size });
    CHECK(stats.frames_ == 2);
    CHECK(stats.input_bytes_ == plain.size());
    CHECK(stats.output_bytes_ == encoded.data_.size());
    REQUIRE(encoded.data_.size() > (2 * contract::frame_header) + 1);
    auto const last = encoded.data_.size() - (2 * contract::frame_header) - 1;
    CHECK(encoded.data_.at(last) == std::byte{ 0 });
    CHECK(dacoexec::lz77::decompress(encoded.data_) == plain);
  }
}

TEST_CASE("D771 views defer input and share a cursor across moves", "[lz77][archive][views]")
{
  namespace views = dacoexec::views;
  std::size_t reads = 0;
  auto const counted = std::views::transform([&](std::byte value) -> std::byte {
    ++reads;
    return value;
  });
  auto encoded = bytes(sample_size, byte_a) | counted | views::encode::lz77();
  auto cursor = encoded.begin();
  CHECK(reads == 0);
  CHECK(*cursor == std::byte{ 'D' });
  auto copy = cursor;
  auto owner = std::move(encoded);
  ++copy;
  CHECK(*cursor == std::byte{ '7' });
  CHECK(*owner.begin() == std::byte{ '7' });
  CHECK(reads == 0);
  auto decoded = fixture("tie.d77") | counted | views::decode::lz77();
  auto first = decoded.begin();
  CHECK(reads == 0);
  CHECK(*first == byte_a);
  auto moved = std::move(decoded);
  auto shared = first;
  std::ranges::advance(shared, sample_size - 1);
  CHECK(*first == byte_b);
  CHECK(*moved.begin() == byte_b);
  ++first;
  CHECK(shared == moved.end());
}

TEST_CASE("D771 checks exact EOF on demand and a failed view stays empty", "[lz77][archive][views]")
{
  namespace views = dacoexec::views;
  auto wire = fixture("repeat.d77");
  wire.push_back(byte_a);
  auto decoded = wire | views::decode::lz77();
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
  auto encoded = throws | views::encode::lz77();
  auto position = encoded.begin();
  std::ranges::advance(position, dacoexec::test::archive::archive_header);
  CHECK_THROWS_AS(*position, dacoexec::test::archive::source_failure);
  CHECK(encoded.begin() == encoded.end());
}

TEST_CASE("D771 reconstructs overlapping matches from plaintext and checks both fields before writing", "[lz77]")
{
  using dacoexec::detail::lz77::expand_match;
  constexpr std::uint64_t distance_bit = 184;
  constexpr std::uint64_t length_bit = 200;
  bytes scratch(window + longest, byte_a);
  for (auto distance : { std::size_t{ 1 }, std::size_t{ 2 }, longest - 1, window }) {
    std::size_t count = window;
    for (std::size_t i = 0; i < window; ++i) { scratch.at(i) = static_cast<std::byte>(i); }
    auto const status = expand_match<window, longest>(scratch, count, { distance, longest, distance_bit, length_bit });
    REQUIRE(status.has_value());
    CHECK(count == scratch.size());
    for (std::size_t i = 0; i < longest; ++i) {
      CHECK(scratch.at(window + i) == static_cast<std::byte>(window - distance + (i % distance)));
    }
  }
  auto const before = scratch;
  std::size_t count = window;
  auto const bad_distance =
    expand_match<window, longest>(scratch, count, { window + 1, longest, distance_bit, length_bit });
  REQUIRE(bad_distance.error_if());
  CHECK(*bad_distance.error_if()
        == dacoexec::failure{ dacoexec::errc::invalid_payload, dacoexec::field::match_distance, distance_bit });
  auto const bad_length = expand_match<window, longest>(
    std::span(scratch).first(scratch.size() - 1), count, { 1, longest, distance_bit, length_bit });
  REQUIRE(bad_length.error_if());
  CHECK(*bad_length.error_if()
        == dacoexec::failure{ dacoexec::errc::invalid_payload, dacoexec::field::match_length, length_bit });
  CHECK(count == window);
  CHECK(scratch == before);
}
