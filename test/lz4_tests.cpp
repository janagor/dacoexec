#include "error_test_utils.hpp"
#include <algorithm>
#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers.hpp>
#include <cstddef>
#include <dacoexec/detail/lz4/decode.hpp>
#include <dacoexec/detail/lz4/encode.hpp>
#include <dacoexec/error.hpp>
#include <random>
#include <span>
#include <vector>

namespace {
namespace raw = dacoexec::detail::lz4;
using bytes = std::vector<std::byte>;
using dacoexec::errc;
using dacoexec::test::error_is;
constexpr std::byte letter{ 'A' };
constexpr std::byte zero{};
constexpr std::byte one{ 1 };
constexpr std::byte full{ 0xff };
constexpr std::byte tail{ 0x50 };
}// namespace

// Literal wire examples and boundary values.
// NOLINTBEGIN(cppcoreguidelines-avoid-magic-numbers,readability-magic-numbers)
TEST_CASE("LZ4 matches can cross a preceding dictionary and overlap their own output", "[lz4]")
{
  bytes const run{ std::byte{ 3 }, one, zero, tail, letter, letter, letter, letter, letter };
  CHECK(raw::decode(run, 12, bytes{ letter }) == bytes(12, letter));
  CHECK_THROWS_MATCHES(raw::decode(run, 12), dacoexec::exception, error_is(errc::invalid_payload));
  bytes dictionary(65536, letter);
  dictionary.front() = zero;
  bytes const far{ std::byte{ 3 }, full, full, tail, letter, letter, letter, letter, letter };
  CHECK(raw::decode(far, 12, dictionary) == bytes(12, letter));
  CHECK_THROWS_MATCHES(
    raw::decode(far, 12, std::span(dictionary).first(65534)), dacoexec::exception, error_is(errc::invalid_payload));
  dictionary = { one, zero };
  bytes const pair{ std::byte{ 3 }, std::byte{ 2 }, zero, tail, letter, letter, letter, letter, letter };
  CHECK(raw::decode(pair, 12, dictionary)
        == bytes{ one, zero, one, zero, one, zero, one, letter, letter, letter, letter, letter });
}

TEST_CASE("LZ4 rejects short fields, bad distances and invalid literal tails", "[lz4]")
{
  auto const reject = [](bytes const &body, errc code) -> void {
    CHECK_THROWS_MATCHES(raw::decode(body, 1024), dacoexec::exception, error_is(code));
  };
  reject({}, errc::truncated_input);
  reject({ std::byte{ 0xf0 }, full }, errc::truncated_input);
  reject({ tail, letter }, errc::truncated_input);
  reject({ std::byte{ 0x10 }, letter, one }, errc::truncated_input);
  reject({ std::byte{ 0x1f }, letter, one, zero, full }, errc::truncated_input);
  reject({ std::byte{ 0x13 }, letter, one, zero }, errc::truncated_input);
  reject({ zero, one, zero }, errc::invalid_payload);
  reject({ std::byte{ 0x10 }, letter, zero, zero }, errc::invalid_payload);
  reject({ std::byte{ 0x12 }, letter, one, zero, tail, letter, letter, letter, letter, letter }, errc::invalid_payload);
  reject(
    { std::byte{ 0x14 }, letter, one, zero, std::byte{ 0x40 }, letter, letter, letter, letter }, errc::invalid_payload);
  CHECK(raw::decode(bytes{ zero }, 0).empty());
  bytes const run{ std::byte{ 0x1f }, letter, one, zero, full, zero, tail, letter, letter, letter, letter, letter };
  CHECK(raw::decode(run, 280) == bytes(280, letter));
  for (auto limit : { 0U, 1U, 4U, 19U, 274U, 279U }) {
    CHECK_THROWS_MATCHES(raw::decode(run, limit), dacoexec::exception, error_is(errc::output_limit_exceeded));
  }
}

TEST_CASE("LZ4 emits exact literal and match extensions, including terminal zero", "[lz4]")
{
  std::mt19937 engine;
  bytes noise(526);
  for (auto &value : noise) { value = static_cast<std::byte>(engine() % 256); }
  auto const exact = [](bytes const &plain, bytes const &wire) -> void {
    CHECK(raw::encode(plain) == wire);
    CHECK(raw::decode(wire, plain.size()) == plain);
  };
  for (auto n :
    { 0U, 1U, 4U, 5U, 11U, 12U, 13U, 14U, 15U, 16U, 254U, 255U, 256U, 269U, 270U, 271U, 524U, 525U, 526U }) {
    bytes const plain(noise.begin(), noise.begin() + n);
    bytes wire{ static_cast<std::byte>(std::min(n, 15U) << 4) };
    if (n >= 15) {
      wire.insert(wire.end(), (n - 15) / 255, full);
      wire.push_back(static_cast<std::byte>((n - 15) % 255));
    }
    wire.insert(wire.end(), plain.begin(), plain.end());
    exact(plain, wire);
  }
  for (unsigned n = 1; n <= 12; ++n) {
    bytes wire{ static_cast<std::byte>(n << 4) };
    wire.insert(wire.end(), n, letter);
    exact(bytes(n, letter), wire);
  }
  for (auto n : { 7U, 18U, 19U, 20U, 254U, 255U, 256U, 273U, 274U, 275U, 528U, 529U, 530U }) {
    bytes wire{ static_cast<std::byte>(16 + std::min(n - 4, 15U)), letter, one, zero };
    if (n >= 19) {
      wire.insert(wire.end(), (n - 19) / 255, full);
      wire.push_back(static_cast<std::byte>((n - 19) % 255));
    }
    wire.push_back(tail);
    wire.insert(wire.end(), 5, letter);
    exact(bytes(n + 6, letter), wire);
  }
  bytes short_match(13, letter);
  short_match.at(5) = one;
  exact(short_match,
    { std::byte{ 0x10 },
      letter,
      one,
      zero,
      std::byte{ 0x80 },
      one,
      letter,
      letter,
      letter,
      letter,
      letter,
      letter,
      letter });
}

TEST_CASE("LZ4 can emit the largest offset and never wraps the next one", "[lz4]")
{
  for (auto n : { 65535U, 65536U }) {
    bytes plain(n + 12, zero);
    plain.front() = letter;
    plain.at(n) = letter;
    auto const wire = raw::encode(plain);
    CHECK(raw::decode(wire, plain.size()) == plain);
    REQUIRE(wire.size() >= 9);
    if (n == 65535) {
      CHECK(wire.at(wire.size() - 9) == std::byte{ 3 });
      CHECK(wire.at(wire.size() - 8) == full);
      CHECK(wire.at(wire.size() - 7) == full);
    }
  }
}

// NOLINTEND(cppcoreguidelines-avoid-magic-numbers,readability-magic-numbers)
