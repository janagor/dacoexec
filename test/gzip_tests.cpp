#include "error_test_utils.hpp"
#include <algorithm>
#include <array>
#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers.hpp>
#include <cstddef>
#include <cstdint>
#include <dacoexec/detail/gzip/stream.hpp>
#include <dacoexec/detail/io/output_sink.hpp>
#include <dacoexec/error.hpp>
#include <iterator>
#include <span>
#include <string_view>
#include <vector>

namespace {
namespace impl = dacoexec::detail::gzip;
using bytes = std::vector<std::byte>;
using dacoexec::detail::io::iterator_sink;
using dacoexec::errc;
using dacoexec::exception;
using dacoexec::test::error_is;

auto pack(std::string_view text) -> bytes
{
  bytes wire;
  iterator_sink sink(std::back_inserter(wire));
  auto const stats = impl::encode(text, sink, 3);
  CHECK(stats.input_bytes_ == text.size());
  CHECK(stats.output_bytes_ == wire.size());
  CHECK(stats.frames_ == 1);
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
  auto const stats = impl::decode(wire, sink, UINT64_MAX);
  CHECK(stats.input_bytes_ == wire.size());
  CHECK(stats.output_bytes_ == plain.size());
  CHECK(stats.frames_ == count);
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
    CHECK_THROWS_MATCHES(unpack(std::span(wire).first(cut)), exception, error_is(errc::truncated_input));
  }
  for (auto index : { 4U, 16U, 18U, 23U, 25U, 26U }) {
    auto corrupt = wire;
    corrupt.at(index) ^= std::byte{ 1 };
    CHECK_THROWS_MATCHES(unpack(corrupt), exception, error_is(errc::checksum_mismatch));
  }
  wire.at(11) = std::byte{ 1 };
  CHECK_THROWS_MATCHES(unpack(wire), exception, error_is(errc::truncated_input));
}

TEST_CASE("gzip rejects malformed member headers, trailers and trailing bytes", "[gzip]")
{
  auto const member = pack("A");
  auto const reject = [&](std::size_t index, unsigned bits, errc code) -> void {
    auto wire = member;
    wire.at(index) ^= static_cast<std::byte>(bits);
    CHECK_THROWS_MATCHES(unpack(wire), exception, error_is(code));
  };
  reject(0, 1, errc::invalid_archive);
  reject(1, 1, errc::invalid_archive);
  reject(2, 1, errc::unsupported_coder);
  for (unsigned flag : { 32U, 64U, 128U }) { reject(3, flag, errc::invalid_archive); }
  reject(member.size() - 8, 1, errc::checksum_mismatch);
  reject(member.size() - 4, 1, errc::invalid_payload);
  auto wire = member;
  wire.push_back(std::byte{});
  CHECK_THROWS_MATCHES(unpack(wire), exception, error_is(errc::invalid_payload));
  wire.back() = std::byte{ 0x1f };
  CHECK_THROWS_MATCHES(unpack(wire), exception, error_is(errc::truncated_input));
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
  CHECK_THROWS_MATCHES(impl::decode(wire, sink, 1), exception, error_is(errc::output_limit_exceeded));
  CHECK(seen == bytes{ std::byte{ 'A' } });
  seen.clear();
  CHECK(impl::decode(wire, sink, 2).frames_ == 3);
  CHECK(seen == expected);
  // A fixed length-three, distance-one match would reference the previous member.
  wire = pack("A");
  wire.insert(wire.end(), impl::header.begin(), impl::header.end());
  wire.insert(wire.end(), { std::byte{ 3 }, std::byte{ 2 }, std::byte{} });
  CHECK_THROWS_MATCHES(unpack(wire), exception, error_is(errc::invalid_payload));
}

// NOLINTEND(cppcoreguidelines-avoid-magic-numbers,readability-magic-numbers)
