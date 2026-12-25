#include "support/encode_cases.hpp"
#include "support/field_checks.hpp"
#include "support/stream_cases.hpp"
#include <algorithm>
#include <array>
#include <catch2/catch_test_macros.hpp>
#include <cstddef>
#include <cstdint>
#include <dacoexec/detail/deflate/encode.hpp>
#include <dacoexec/detail/gzip/format.hpp>
#include <dacoexec/detail/io/output_sink.hpp>
#include <dacoexec/errc.hpp>
#include <dacoexec/gzip.hpp>
#include <filesystem>
#include <fstream>
#include <ios>
#include <iterator>
#include <ranges>
#include <span>
#include <sstream>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

namespace {
namespace wrapped = dacoexec::gzip;
namespace impl = dacoexec::detail::gzip;
using decoder = dacoexec::gzip::decoder;
using dacoexec::test::read_stream;
using dacoexec::test::checked_stats;
using dacoexec::test::stream_error;
using bytes = std::vector<std::byte>;
using dacoexec::detail::io::iterator_sink;
using dacoexec::errc;

auto pack(std::string_view text) -> bytes
{
  bytes wire;
  iterator_sink sink(std::back_inserter(wire));
  auto const stats = dacoexec::test::encode_checked(text, sink, wrapped::encode_options{ .block_size_ = 3 });
  CHECK(stats.input_bytes_ == text.size());
  CHECK(stats.output_bytes_ == wire.size());
  CHECK(stats.members_ == 1);
  return wire;
}
}// namespace

TEST_CASE("gzip writes a deterministic member with IEEE CRC32 and wrapping ISIZE", "[gzip]")
{
  constexpr std::array<unsigned char, 20> empty{ 0x1f, 0x8b, 8, 0, 0, 0, 0, 0, 0, 0xff, 3 };
  CHECK(std::ranges::equal(pack(""), std::as_bytes(std::span(empty))));
  auto const wire = pack("123456789");
  CHECK(pack("123456789") == wire);
  constexpr std::array<unsigned char, 8> trailer{ 0x26, 0x39, 0xf4, 0xcb, 9, 0, 0, 0 };
  REQUIRE(wire.size() >= trailer.size());
  CHECK(std::ranges::equal(std::span(wire).last(trailer.size()), std::as_bytes(std::span(trailer))));
  constexpr std::uint64_t wrap = std::uint64_t{ 1 } << 32U;
  CHECK(impl::isize(wrap - 1) == UINT32_MAX);
  CHECK(impl::isize(wrap) == 0);
  CHECK(impl::isize(wrap + 1) == 1);
}

namespace {
auto unpack(std::span<std::byte const> wire, std::uint64_t count = 1) -> bytes
{
  bytes plain;
  iterator_sink sink(std::back_inserter(plain));
  auto const stats = checked_stats(read_stream<decoder>(wire, sink));
  CHECK(stats.input_bytes_ == wire.size());
  CHECK(stats.output_bytes_ == plain.size());
  CHECK(stats.members_ == count);
  return plain;
}
}// namespace

// NOLINTBEGIN(cppcoreguidelines-avoid-magic-numbers,readability-magic-numbers) Exact RFC 1952 wire values and offsets.
TEST_CASE("gzip consumes optional fields incrementally and verifies FHCRC", "[gzip]")
{
  // FTEXT, FEXTRA (subfield AB), FNAME, FCOMMENT, FHCRC. Python zlib.crc32 gives 94f0eafb.
  constexpr std::array<unsigned char, 27> fields{ 0x1f,
    0x8b,
    8,
    31,
    0x12,
    0x34,
    0x56,
    0x78,
    2,
    3,
    5,
    0,
    'A',
    'B',
    1,
    0,
    0xff,
    '.',
    '.',
    '/',
    'x',
    0,
    'o',
    'k',
    0,
    0xfb,
    0xea };
  auto const prefix = std::as_bytes(std::span(fields));
  bytes wire(prefix.begin(), prefix.end());
  auto const member = pack("A");
  auto const payload = std::span(member).subspan(impl::header.size());
  wire.insert(wire.end(), payload.begin(), payload.end());
  CHECK(unpack(wire) == bytes{ std::byte{ 'A' } });
  for (std::size_t cut = 0; cut < wire.size(); ++cut) {
    CHECK(stream_error<decoder>(std::span(wire).first(cut)) == errc::truncated_input);
  }
  for (auto index : { 4U, 16U, 18U, 23U, 25U, 26U }) {
    auto corrupt = wire;
    corrupt.at(index) ^= std::byte{ 1 };
    CHECK(stream_error<decoder>(corrupt) == errc::checksum_mismatch);
  }
  wire.at(11) = std::byte{ 1 };
  CHECK(stream_error<decoder>(wire) == errc::truncated_input);
}

TEST_CASE("gzip rejects malformed member headers, trailers and trailing bytes", "[gzip]")
{
  auto const member = pack("A");
  auto const reject = [&](std::size_t index, unsigned bits, errc code) -> void {
    auto wire = member;
    wire.at(index) ^= static_cast<std::byte>(bits);
    CHECK(stream_error<decoder>(wire) == code);
  };
  reject(0, 1, errc::invalid_archive);
  reject(1, 1, errc::invalid_archive);
  reject(2, 1, errc::unsupported_coder);
  for (unsigned const flag : { 32U, 64U, 128U }) { reject(3, flag, errc::invalid_archive); }
  reject(member.size() - 8, 1, errc::checksum_mismatch);
  reject(member.size() - 4, 1, errc::invalid_payload);
  auto wire = member;
  wire.push_back(std::byte{});
  CHECK(stream_error<decoder>(wire) == errc::invalid_payload);
  wire.back() = std::byte{ 0x1f };
  CHECK(stream_error<decoder>(wire) == errc::truncated_input);
}

TEST_CASE("gzip resets history and checks limits across independent members", "[gzip]")
{
  auto wire = pack("A");
  auto const empty = pack("");
  wire.insert(wire.end(), empty.begin(), empty.end());
  auto const second = pack("B");
  wire.insert(wire.end(), second.begin(), second.end());
  bytes const expected{ std::byte{ 'A' }, std::byte{ 'B' } };
  CHECK(unpack(wire, 3) == expected);
  bytes seen;
  iterator_sink sink(std::back_inserter(seen));
  auto const failure = read_stream<decoder>(wire, sink, { 1 });
  REQUIRE_FALSE(failure.has_value());
  CHECK(failure.error_if()->code_ == errc::output_limit_exceeded);
  CHECK(seen == bytes{ std::byte{ 'A' } });
  seen.clear();
  CHECK(checked_stats(read_stream<decoder>(wire, sink, { 2 })).members_ == 3);
  CHECK(seen == expected);
  // A fixed length-three, distance-one match would reference the previous member.
  wire = pack("A");
  wire.insert(wire.end(), impl::header.begin(), impl::header.end());
  wire.insert(wire.end(), { std::byte{ 3 }, std::byte{ 2 }, std::byte{} });
  CHECK(stream_error<decoder>(wire) == errc::invalid_payload);
}

// NOLINTEND(cppcoreguidelines-avoid-magic-numbers,readability-magic-numbers)
namespace {

// Template deduction requires an actual span, even for the fixed-size framing bytes.
struct span_sink
{
  bytes output_;

  template<std::size_t extent> void write(std::span<std::byte const, extent> data)
  { output_.insert(output_.end(), data.begin(), data.end()); }
};

static_assert(dacoexec::detail::io::byte_output_sink<span_sink>);

struct throwing_sink
{
  static void write([[maybe_unused]] std::span<std::byte const> data) { throw std::logic_error("sink"); }
};
}// namespace

TEST_CASE("gzip sends the entire stream to sinks that deduce the span extent", "[gzip]")
{
  constexpr std::string_view plain = "Wikipedia";
  span_sink wire;
  auto const encoded = dacoexec::test::encode_checked(plain, wire, wrapped::encode_options{});
  CHECK(wire.output_ == dacoexec::test::encode_bytes<wrapped::encode_options>(plain));
  CHECK(encoded.output_bytes_ == wire.output_.size());
  span_sink decoded;
  auto const stats = checked_stats(read_stream<decoder>(wire.output_, decoded));
  CHECK(std::ranges::equal(decoded.output_, std::as_bytes(std::span(plain))));
  CHECK(stats.output_bytes_ == plain.size());
}

TEST_CASE("gzip reads Python's RFC 1952 fixture and reproduces the reference member", "[gzip]")
{
  std::ifstream file(std::filesystem::path(DACOEXEC_FIXTURE_DIR) / "gzip" / "wikipedia.gz", std::ios::binary);
  REQUIRE(file.is_open());
  auto source = std::ranges::subrange(std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>{});
  std::ostringstream stream;
  auto const stats = checked_stats(read_stream<decoder>(source, stream));
  constexpr std::string_view expected = "Wikipedia";
  CHECK(stream.str() == expected);
  CHECK(stats.output_bytes_ == expected.size());
  CHECK(stats.members_ == 1);
  auto const wire = dacoexec::test::encode_bytes<wrapped::encode_options>(expected);
  CHECK(stats.input_bytes_ == wire.size());
  file.clear();
  file.seekg(0);
  std::vector<char> const data{ std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>() };
  CHECK(std::ranges::equal(wire, std::as_bytes(std::span(data))));
  REQUIRE(wire.size() > impl::header.size() + impl::trailer_size);
  for (std::size_t cut = 0; cut < wire.size(); ++cut) {
    CHECK(stream_error<decoder>(std::span(wire).first(cut)) == errc::truncated_input);
  }
}

TEST_CASE("gzip counts complete streams and limits plaintext across blocks", "[gzip]")
{
  constexpr std::size_t small = 3;
  for (auto block : { std::size_t{ 1 }, small, dacoexec::detail::deflate::max_block_size }) {
    for (auto count : { std::size_t{ 0 }, block - 1, block, block + 1, block * 2 }) {
      std::string const plain(count, 'A');
      std::istringstream input(plain);
      auto source = std::ranges::subrange(std::istreambuf_iterator<char>(input), std::istreambuf_iterator<char>{});
      bytes wire;
      auto const stats = checked_stats(dacoexec::test::write_stream(
        source, std::back_inserter(wire), wrapped::encode_options{ .block_size_ = block }));
      CHECK(stats.input_bytes_ == count);
      CHECK(stats.output_bytes_ == wire.size());
      CHECK(stats.members_ == 1);
      std::ostringstream stream;
      auto const second =
        dacoexec::test::encode_checked(plain, stream, wrapped::encode_options{ .block_size_ = block });
      CHECK(second.output_bytes_ == wire.size());
      auto const encoded = stream.str();
      CHECK(std::ranges::equal(std::as_bytes(std::span(encoded)), wire));
      for (auto limit : { count, count + 1 }) {
        bytes decoded;
        auto const read =
          checked_stats(read_stream<decoder>(wire, std::back_inserter(decoded), { .max_output_bytes_ = limit }));
        CHECK(read.input_bytes_ == wire.size());
        CHECK(read.output_bytes_ == count);
        CHECK(read.members_ == stats.members_);
        CHECK(std::ranges::equal(decoded, std::as_bytes(std::span(plain))));
      }
      if (count != 0) {
        for (auto limit : { std::size_t{ 0 }, count - 1 }) {
          CHECK(stream_error<decoder>(wire, { .max_output_bytes_ = limit }) == errc::output_limit_exceeded);
        }
      }
    }
  }
}

TEST_CASE("gzip validates options before I/O, propagates client failures and publishes before checksum validation",
  "[gzip]")
{
  constexpr std::string_view plain = "late checksum";
  auto broken = plain | std::views::transform([](char) -> char { throw std::logic_error("source"); });
  for (auto size : { std::size_t{ 0 }, dacoexec::detail::deflate::max_block_size + 1 }) {
    CHECK(dacoexec::test::field_error(
            dacoexec::test::write_stream(broken, throwing_sink{}, wrapped::encode_options{ .block_size_ = size }))
          == errc::invalid_argument);
  }
  CHECK_THROWS_AS(dacoexec::test::encode_bytes<wrapped::encode_options>(broken), std::logic_error);
  CHECK_THROWS_AS(dacoexec::test::valid_stream<decoder>(broken), std::logic_error);
  CHECK_THROWS_AS(dacoexec::test::write_stream(plain, throwing_sink{}, wrapped::encode_options{}), std::logic_error);
  auto wire = dacoexec::test::encode_bytes<wrapped::encode_options>(plain);
  CHECK_THROWS_AS(read_stream<decoder>(wire, throwing_sink{}), std::logic_error);
  wire.at(wire.size() - impl::trailer_size) ^= std::byte{ 1 };
  std::ostringstream output;
  auto const failure = read_stream<decoder>(wire, output);
  REQUIRE_FALSE(failure.has_value());
  CHECK(failure.error_if()->code_ == errc::checksum_mismatch);
  CHECK(output.str() == plain);
  constexpr std::array<signed char, 3> signed_bytes{ -1, 0, 1 };
  constexpr std::array<unsigned char, 3> unsigned_bytes{ 255, 0, 1 };
  constexpr std::array<char8_t, 3> utf8_bytes{ 255, 0, 1 };
  CHECK(dacoexec::test::encode_bytes<wrapped::encode_options>(signed_bytes)
        == dacoexec::test::encode_bytes<wrapped::encode_options>(unsigned_bytes));
  CHECK(dacoexec::test::encode_bytes<wrapped::encode_options>(utf8_bytes)
        == dacoexec::test::encode_bytes<wrapped::encode_options>(unsigned_bytes));
}

TEST_CASE("gzip streams independent members through a single-pass source and reports a late failure", "[gzip]")
{
  std::ostringstream wire;
  for (std::string_view const text : { "abc", "", "def" }) {
    CHECK(dacoexec::test::encode_checked(text, wire, wrapped::encode_options{}).members_ == 1);
  }
  std::istringstream input(wire.str());
  auto source = std::ranges::subrange(std::istreambuf_iterator<char>(input), std::istreambuf_iterator<char>{});
  std::ostringstream plain;
  auto const stats = checked_stats(read_stream<decoder>(source, plain, { .max_output_bytes_ = 6 }));
  CHECK(stats.input_bytes_ == wire.str().size());
  CHECK(stats.output_bytes_ == plain.str().size());
  CHECK(stats.members_ == 3);
  CHECK(plain.str() == "abcdef");
  auto pair = dacoexec::test::encode_bytes<wrapped::encode_options>(std::string_view("abc"));
  auto second = dacoexec::test::encode_bytes<wrapped::encode_options>(std::string_view("def"));
  second.at(second.size() - impl::trailer_size) ^= std::byte{ 1 };
  pair.insert(pair.end(), second.begin(), second.end());
  std::ostringstream prefix;
  auto const failure = read_stream<decoder>(pair, prefix);
  REQUIRE_FALSE(failure.has_value());
  CHECK(failure.error_if()->code_ == errc::checksum_mismatch);
  CHECK(prefix.str() == "abcdef");
}
