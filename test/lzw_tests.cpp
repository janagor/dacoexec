#include "error_test_utils.hpp"
#include <algorithm>
#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers.hpp>
#include <cstddef>
#include <cstdint>
#include <dacoexec/detail/lzw/codes.hpp>
#include <dacoexec/detail/lzw/dictionary.hpp>
#include <dacoexec/error.hpp>
#include <map>
#include <random>
#include <string>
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
}

auto rejects(bytes const &body, std::size_t size) -> void
{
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
  rejects(body, size - 1);
}
