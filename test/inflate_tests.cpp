#include "support/stream_cases.hpp"
#include <algorithm>
#include <array>
#include <catch2/catch_message.hpp>
#include <catch2/catch_test_macros.hpp>
#include <cstddef>
#include <cstdint>
#include <dacoexec/deflate.hpp>
#include <dacoexec/error.hpp>
#include <iterator>
#include <ranges>
#include <span>
#include <sstream>
#include <stdexcept>
#include <string>
#include <vector>

namespace {
namespace raw = dacoexec::deflate;
using dacoexec::errc;
namespace host = dacoexec::test;
using bytes = std::vector<std::byte>;
using packed = std::vector<unsigned char>;

constexpr std::size_t stored_header = 5;
constexpr std::uint64_t test_limit = 65536;

auto decode(packed const &source, std::uint64_t limit = test_limit) -> bytes
{
  bytes result;
  auto const stats = host::checked_stats(
    host::read_stream<raw::decoder>(source, std::back_inserter(result), { .max_output_bytes_ = limit }));
  CHECK(stats.input_bytes_ == source.size());
  CHECK(stats.output_bytes_ == result.size());
  return result;
}

auto rejected(packed const &source, std::uint64_t limit = test_limit) -> errc
{ return host::stream_error<raw::decoder>(source, { .max_output_bytes_ = limit }); }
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
  CHECK(rejected(source, expected.size() - 1) == errc::output_limit_exceeded);
  CHECK(rejected(source, 0) == errc::output_limit_exceeded);
}

TEST_CASE("Inflate accepts empty fixed and stored blocks and validates boundaries", "[inflate]")
{
  CHECK(decode({ 3, 0 }, 0).empty());
  CHECK(decode({ 3, 252 }, 0).empty());
  CHECK(decode({ 1, 0, 0, 255, 255 }, 0).empty());
  CHECK(rejected({ 7 }) == errc::invalid_payload);
  CHECK(rejected({ 1, 0, 0, 255, 0 }) == errc::invalid_payload);
  CHECK(rejected({ 1, 1, 0, 254, 255 }) == errc::truncated_input);
  CHECK(rejected({ 3, 0, 0 }) == errc::invalid_payload);
  CHECK(rejected({ 0, 0, 0, 255, 255 }) == errc::truncated_input);
  CHECK(rejected({ 3, 35, 0 }) == errc::invalid_payload);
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
    CHECK(rejected(source) == errc::invalid_payload);
  }
}

TEST_CASE("Inflate switches blocks at arbitrary bit boundaries and keeps its 32 KiB window", "[inflate]")
{
  // Fixed 'A', EOB at bit 18, then another fixed block copying from it.
  packed const linked{ 0x72, 4, 0x0c, 8, 0 };
  std::ostringstream stream;
  auto const stats = host::checked_stats(host::read_stream<raw::decoder>(linked, stream));
  CHECK(stats.blocks_ == 2);
  CHECK(stats.input_bytes_ == linked.size());
  CHECK(stats.output_bytes_ == 4);
  CHECK(stream.str() == "AAAA");
  // Fixed 'A', EOB at bit 18, then stored 'B' with LEN at bit 24.
  CHECK(decode({ 0x72, 4, 4, 1, 0, 254, 255, 'B' }) == bytes{ std::byte{ 'A' }, std::byte{ 'B' } });

  constexpr std::size_t window = 32768;
  // Store a full window plus one byte, then copy 3 at distance 32768
  // (distance symbol 29 with all 13 extension bits set).
  constexpr std::array<unsigned char, 9> first{ 0, 1, 128, 254, 127, 0, 'X', 'Y', 'Z' };
  constexpr std::array<unsigned char, 5> last{ 3, 0xde, 0xff, 0x0f, 0 };
  packed source(first.begin(), first.end());
  source.resize(stored_header + window + 1);
  source.insert(source.end(), last.begin(), last.end());
  auto const decoded = host::valid_stream<raw::decoder>(source, { .max_output_bytes_ = window + 4 });
  REQUIRE(decoded.size() == window + 4);
  CHECK(std::ranges::equal(std::span(decoded).last(3), bytes{ std::byte{ 'X' }, std::byte{ 'Y' }, std::byte{ 'Z' } }));
  CHECK(host::stream_error<raw::decoder>(source, { .max_output_bytes_ = window + 3 }) == errc::output_limit_exceeded);
}

TEST_CASE("Inflate rejects reserved fixed symbols and every short prefix", "[inflate]")
{
  // Fixed 286 and 287, then literal A and a length with distance 30/31.
  for (auto const &bad : std::vector<packed>{ { 27, 3 }, { 27, 7 }, { 115, 4, 62 }, { 115, 4, 126 } }) {
    CHECK(host::stream_error<raw::decoder>(bad) == errc::invalid_payload);
  }
  for (auto const &valid : std::vector<packed>{
         { 1, 1, 0, 254, 255, 'A' },
         { 0x73, 4, 2, 0 },
         { 5, 192, 181, 9, 0, 0, 0, 0, 160, 219, 252, 255, 41, 17 },
         { 237, 192, 181, 9, 0, 0, 0, 0, 160, 255, 191, 246, 18, 1 }// 286 literal/length positions
       }) {
    CHECK_NOTHROW(host::valid_stream<raw::decoder>(valid));
    for (std::size_t count = 0; count < valid.size(); ++count) {
      CHECK(host::stream_error<raw::decoder>(std::span(valid).first(count)) == errc::truncated_input);
    }
  }
}

namespace {
struct counting_sink
{
  std::size_t size_ = 0;

  void write(std::span<std::byte const> chunk) { size_ += chunk.size(); }
};

struct broken_sink
{
  static void write([[maybe_unused]] std::span<std::byte const> chunk) { throw std::runtime_error("sink"); }
};
}// namespace

TEST_CASE("Inflate accepts single-pass byte sources and propagates caller failures", "[inflate]")
{
  packed const encoded{ 0x73, 4, 0 };
  bytes const expected{ std::byte{ 'A' } };
  CHECK(host::valid_stream<raw::decoder>(encoded, { .max_output_bytes_ = 1 }) == expected);
  CHECK(host::valid_stream<raw::decoder>(encoded, { .max_output_bytes_ = 2 }) == expected);
  CHECK(host::stream_error<raw::decoder>(encoded, { .max_output_bytes_ = 0 }) == errc::output_limit_exceeded);
  CHECK(host::valid_stream<raw::decoder>(bytes{ std::byte{ 0x73 }, std::byte{ 4 }, std::byte{ 0 } }) == expected);
  CHECK(host::valid_stream<raw::decoder>(std::array<signed char, 3>{ 0x73, 4, 0 }) == expected);
  CHECK(host::valid_stream<raw::decoder>(std::array<char8_t, 3>{ 0x73, 4, 0 }) == expected);
  std::istringstream input(std::string(encoded.begin(), encoded.end()));
  auto source = std::ranges::subrange(std::istreambuf_iterator<char>(input), std::istreambuf_iterator<char>{});
  counting_sink sink;
  auto const stats = host::checked_stats(host::read_stream<raw::decoder>(source, sink));
  CHECK(stats.output_bytes_ == 1);
  CHECK(sink.size_ == 1);
  auto broken = encoded | std::views::transform([](unsigned char) -> char { throw std::runtime_error("source"); });
  CHECK_THROWS_AS(host::valid_stream<raw::decoder>(broken), std::runtime_error);
  CHECK_THROWS_AS(host::read_stream<raw::decoder>(encoded, broken_sink{}), std::runtime_error);
  // A full output chunk may be published before trailing input is detected.
  constexpr std::array<unsigned char, stored_header> header{ 1, 0, 16, 255, 239 };
  packed large(header.begin(), header.end());
  constexpr std::size_t chunk = 4096;
  large.resize(stored_header + chunk + 1);
  counting_sink prefix;
  auto const result = host::read_stream<raw::decoder>(large, prefix);
  REQUIRE(result.error_if());
  CHECK(result.error_if()->code_ == errc::invalid_payload);
  CHECK(prefix.size_ == chunk);
}
