#include "error_test_utils.hpp"
#include <catch2/catch_message.hpp>
#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers.hpp>
#include <cstddef>
#include <cstdint>
#include <dacoexec/detail/deflate/inflate.hpp>
#include <dacoexec/detail/io/output_sink.hpp>
#include <dacoexec/error.hpp>
#include <iterator>
#include <vector>

namespace {
namespace raw = dacoexec::detail::deflate;
using dacoexec::errc;
using dacoexec::exception;
using dacoexec::test::error_is;
using bytes = std::vector<std::byte>;
using packed = std::vector<unsigned char>;

constexpr std::uint64_t test_limit = 65536;

auto decode(packed const &source, std::uint64_t limit = test_limit) -> bytes
{
  bytes result;
  dacoexec::detail::io::iterator_sink sink(std::back_inserter(result));
  auto const stats = raw::inflate(source, sink, limit);
  CHECK(stats.input_bytes_ == source.size());
  CHECK(stats.output_bytes_ == result.size());
  return result;
}
}// namespace

// Hand-packed RFC 1951 vectors. A three-byte stored block is followed
// by a fixed block containing a six-byte match at distance three.
TEST_CASE("Inflate retains stored history for overlapping fixed matches", "[inflate]")
{
  packed const source{ 0, 3, 0, 252, 255, 'a', 'b', 'c', 131, 32, 0 };
  bytes const expected{ std::byte{ 'a' },
    std::byte{ 'b' },
    std::byte{ 'c' },
    std::byte{ 'a' },
    std::byte{ 'b' },
    std::byte{ 'c' },
    std::byte{ 'a' },
    std::byte{ 'b' },
    std::byte{ 'c' } };
  CHECK(decode(source, expected.size()) == expected);
  CHECK_THROWS_MATCHES(decode(source, expected.size() - 1), exception, error_is(errc::output_limit_exceeded));
  CHECK_THROWS_MATCHES(decode(source, 0), exception, error_is(errc::output_limit_exceeded));
}

TEST_CASE("Inflate accepts empty fixed and stored blocks and validates boundaries", "[inflate]")
{
  CHECK(decode({ 3, 0 }, 0).empty());
  CHECK(decode({ 3, 252 }, 0).empty());
  CHECK(decode({ 1, 0, 0, 255, 255 }, 0).empty());
  CHECK_THROWS_MATCHES(decode({ 7 }), exception, error_is(errc::invalid_payload));
  CHECK_THROWS_MATCHES(decode({ 1, 0, 0, 255, 0 }), exception, error_is(errc::invalid_payload));
  CHECK_THROWS_MATCHES(decode({ 1, 1, 0, 254, 255 }), exception, error_is(errc::truncated_input));
  CHECK_THROWS_MATCHES(decode({ 3, 0, 0 }), exception, error_is(errc::invalid_payload));
  CHECK_THROWS_MATCHES(decode({ 0, 0, 0, 255, 255 }), exception, error_is(errc::truncated_input));
  CHECK_THROWS_MATCHES(decode({ 3, 35, 0 }), exception, error_is(errc::invalid_payload));
}

// Hand-packed dynamic blocks. The code-length tree assigns 00, 01,
// 10, 110 and 111 to symbols 0, 1, 16, 17 and 18 respectively.
TEST_CASE("Inflate expands dynamic widths across literal and distance alphabets", "[inflate]")
{
  // Singleton end-of-block and no distances.
  CHECK(decode({ 5, 192, 181, 9, 0, 0, 0, 0, 160, 255, 191, 22 }).empty());
  // Literal 'A', then end-of-block.
  CHECK(decode({ 5, 192, 181, 9, 0, 0, 0, 0, 160, 219, 252, 255, 41, 17 }) == bytes{ std::byte{ 'A' } });
  // Repeat 16 copies width one from symbol 256 to 257 and both distances.
  CHECK(decode({ 13, 193, 181, 9, 0, 0, 0, 0, 160, 255, 191, 54, 0 }).empty());
  // A short zero run, a repeat of zero, and all 32 distance positions.
  CHECK(decode({ 5, 194, 181, 9, 0, 0, 0, 0, 160, 255, 191, 118, 0 }).empty());
  CHECK(decode({ 5, 195, 181, 9, 0, 0, 0, 0, 160, 255, 191, 150, 0 }).empty());
  CHECK(decode({ 5, 223, 181, 9, 0, 0, 0, 0, 160, 255, 191, 246, 21 }).empty());
}

TEST_CASE("Inflate rejects invalid dynamic headers and missing distances", "[inflate]")
{
  for (auto const &source : std::vector<packed>{
         { 245 },
         { 253 },// 287 or 288 literal/length entries
         { 5, 0, 0, 0 },// missing header tree
         { 5, 192, 181, 9, 0, 0, 0, 0, 160, 0 },// repeat before first width
         { 5, 194, 181, 9, 0, 0, 0, 0, 160, 255, 191, 150, 0 },// repeat 16 overrun
         { 5, 194, 181, 9, 0, 0, 0, 0, 160, 255, 191, 118, 1 },// repeat 17 overrun
         { 5, 192, 181, 9, 0, 0, 0, 0, 160, 255, 239, 6 },// repeat 18 overrun
         { 5, 192, 181, 9, 0, 0, 0, 0, 160, 255, 223, 6 },// missing end-of-block
         { 13, 192, 181, 9, 0, 0, 0, 0, 160, 255, 175, 86, 1 },// oversubscribed literal tree
         { 13, 192, 181, 9, 0, 0, 0, 0, 160, 255, 191, 86, 2 }// match with empty distance tree
       }) {
    CAPTURE(source);
    CHECK_THROWS_MATCHES(decode(source), exception, error_is(errc::invalid_payload));
  }
}
