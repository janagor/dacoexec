#include "error_test_utils.hpp"
#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers.hpp>
#include <cstddef>
#include <cstdint>
#include <dacoexec/detail/lz78/dictionary.hpp>
#include <dacoexec/detail/lz78/pairs.hpp>
#include <dacoexec/error.hpp>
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
}

auto rejects(bytes const &body, std::size_t size) -> void
{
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
  constexpr std::size_t depth = 4096;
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
