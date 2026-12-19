#include "error_test_utils.hpp"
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
