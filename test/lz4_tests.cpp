#include "error_test_utils.hpp"
#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers.hpp>
#include <cstddef>
#include <dacoexec/detail/lz4/decode.hpp>
#include <dacoexec/error.hpp>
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

// NOLINTEND(cppcoreguidelines-avoid-magic-numbers,readability-magic-numbers)
