#include "error_test_utils.hpp"
#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers.hpp>
#include <cstddef>
#include <dacoexec/detail/lz77/history.hpp>
#include <dacoexec/detail/lz77/matcher.hpp>
#include <dacoexec/detail/lz77/tokens.hpp>
#include <dacoexec/error.hpp>
#include <random>
#include <span>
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
  plain.insert(plain.begin() + 1, byte_b);
  CHECK(decode_tokens(encode_tokens(plain), plain.size()) == plain);
}

TEST_CASE("LZ77 rejects short groups, invalid matches, unused flags and trailing input", "[lz77]")
{
  auto const rejects = [](bytes const &body, std::size_t size) -> void {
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
