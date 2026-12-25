#include "support/encode_cases.hpp"
#include "support/field_checks.hpp"
#include "support/stream_cases.hpp"
#include <algorithm>
#include <array>
#include <catch2/catch_test_macros.hpp>
#include <cstddef>
#include <cstdint>
#include <dacoexec/deflate.hpp>
#include <dacoexec/detail/deflate/bits.hpp>
#include <dacoexec/detail/deflate/encode.hpp>
#include <dacoexec/detail/io/output_sink.hpp>
#include <dacoexec/detail/lz77/matcher.hpp>
#include <dacoexec/detail/zlib/format.hpp>
#include <dacoexec/errc.hpp>
#include <dacoexec/zlib.hpp>
#include <filesystem>
#include <fstream>
#include <initializer_list>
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
namespace wrapped = dacoexec::zlib;
namespace impl = dacoexec::detail::zlib;
using decoder = dacoexec::zlib::decoder;
using dacoexec::test::read_stream;
using dacoexec::test::checked_stats;
using dacoexec::test::stream_error;
namespace raw = dacoexec::detail::deflate;
using bytes = std::vector<std::byte>;
using dacoexec::detail::io::iterator_sink;
using dacoexec::errc;

auto unpack(std::span<std::byte const> encoded) -> bytes
{
  bytes plain;
  iterator_sink sink(std::back_inserter(plain));
  auto const stats = checked_stats(read_stream<decoder>(encoded, sink));
  CHECK(stats.input_bytes_ == encoded.size());
  CHECK(stats.output_bytes_ == plain.size());
  return plain;
}
}// namespace

TEST_CASE("zlib writes the RFC 1950 header and big-endian Adler-32", "[zlib]")
{
  constexpr std::string_view text = "Wikipedia";
  constexpr std::uint32_t expected = 0x11e60398;
  impl::adler32 sum;
  CHECK(sum.value() == 1);
  auto const plain = std::as_bytes(std::span(text));
  sum.update(plain.first(4));
  sum.update(plain.subspan(4));
  CHECK(sum.value() == expected);
  bytes encoded;
  iterator_sink sink(std::back_inserter(encoded));
  auto const stats = dacoexec::test::encode_checked(text, sink, wrapped::encode_options{});
  constexpr std::array prefix{ std::byte{ 0x78 }, std::byte{ 0x9c } };
  constexpr std::array suffix{ std::byte{ 0x11 }, std::byte{ 0xe6 }, std::byte{ 0x03 }, std::byte{ 0x98 } };
  CHECK(stats.input_bytes_ == text.size());
  CHECK(stats.output_bytes_ == encoded.size());
  CHECK(stats.blocks_ == 1);
  REQUIRE(encoded.size() > impl::overhead);
  CHECK(std::ranges::equal(prefix, std::span(encoded).first(prefix.size())));
  CHECK(std::ranges::equal(suffix, std::span(encoded).last(suffix.size())));
  CHECK(std::ranges::equal(unpack(encoded), plain));
  for (std::size_t cut = 0; cut < encoded.size(); ++cut) {
    CHECK(stream_error<decoder>(std::span(encoded).first(cut)) == errc::truncated_input);
  }
  auto twice = encoded;
  twice.insert(twice.end(), encoded.begin(), encoded.end());
  CHECK(stream_error<decoder>(twice) == errc::invalid_payload);
  encoded.back() ^= std::byte{ 1 };
  CHECK(stream_error<decoder>(encoded) == errc::checksum_mismatch);
}

TEST_CASE("zlib distinguishes malformed and unsupported headers from corrupt blocks", "[zlib]")
{
  auto const reject = [](std::initializer_list<unsigned char> data, errc code) -> void {
    CHECK(stream_error<decoder>(std::as_bytes(std::span(data))) == code);
  };
  // Each test except the first has a correct FCHECK.
  // NOLINTBEGIN(cppcoreguidelines-avoid-magic-numbers,readability-magic-numbers) Exact wire bytes.
  reject({ 0x78, 0x9d }, errc::invalid_archive);
  reject({ 0x88, 0x1c }, errc::invalid_archive);
  reject({ 0x77, 0x09 }, errc::unsupported_coder);
  reject({ 0x78, 0x20 }, errc::unsupported_coder);
  reject({ 0x78, 0x9c, 0x07 }, errc::invalid_payload);
  // NOLINTEND(cppcoreguidelines-avoid-magic-numbers,readability-magic-numbers)
}

TEST_CASE("zlib bounds matches by the advertised window across blocks", "[zlib]")
{
  constexpr std::size_t window = 256;
  constexpr std::size_t length = 3;
  // A stored block of 257 zeros followed by a fixed match. Both
  // distances produce the same 260 zeros with Adler-32 01040001.
  bytes const prefix(window + 1);
  constexpr std::array small{ std::byte{ 0x08 }, std::byte{ 0x1d } };
  constexpr std::array larger{ std::byte{ 0x18 }, std::byte{ 0x19 } };
  for (auto distance : { window, window + 1 }) {
    bytes encoded(small.begin(), small.end());
    iterator_sink sink(std::back_inserter(encoded));
    raw::bit_writer output(sink);
    REQUIRE(raw::write_stored(output, prefix, false).has_value());
    std::array const tokens{ dacoexec::detail::lz77::token{ .length_ = length, .distance_ = distance } };
    REQUIRE(raw::write_fixed(output, tokens, true).has_value());
    REQUIRE(output.align().has_value());
    encoded.insert(encoded.end(), { std::byte{ 1 }, std::byte{ 4 }, std::byte{}, std::byte{ 1 } });
    bytes const expected(prefix.size() + length);
    if (distance == window) {
      CHECK(unpack(encoded) == expected);
    } else {
      CHECK(stream_error<decoder>(encoded) == errc::invalid_payload);
    }
    std::ranges::copy(larger, encoded.begin());
    CHECK(unpack(encoded) == expected);
  }
}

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

TEST_CASE("zlib sends the entire stream to sinks that deduce the span extent", "[zlib]")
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

TEST_CASE("zlib reads Python's RFC 1950 fixture and preserves raw wire bytes", "[zlib]")
{
  std::ifstream file(std::filesystem::path(DACOEXEC_FIXTURE_DIR) / "zlib" / "wikipedia.z", std::ios::binary);
  REQUIRE(file.is_open());
  auto source = std::ranges::subrange(std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>{});
  std::ostringstream stream;
  auto const stats = checked_stats(read_stream<decoder>(source, stream));
  constexpr std::string_view expected = "Wikipedia";
  CHECK(stream.str() == expected);
  CHECK(stats.output_bytes_ == expected.size());
  CHECK(stats.blocks_ == 1);
  auto const wire = dacoexec::test::encode_bytes<wrapped::encode_options>(expected);
  CHECK(stats.input_bytes_ == wire.size());
  file.clear();
  file.seekg(0);
  std::vector<char> const data{ std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>() };
  CHECK(std::ranges::equal(wire, std::as_bytes(std::span(data))));
  REQUIRE(wire.size() > impl::overhead);
  auto const payload = std::span(wire).subspan(impl::header.size());
  CHECK(std::ranges::equal(payload.first(payload.size() - impl::trailer_size),
    dacoexec::test::encode_bytes<dacoexec::deflate::encode_options>(expected)));
  CHECK(dacoexec::test::stream_error<dacoexec::deflate::decoder>(payload) == errc::invalid_payload);
}

TEST_CASE("zlib counts complete streams and limits plaintext across blocks", "[zlib]")
{
  constexpr std::size_t small = 3;
  for (auto block : { std::size_t{ 1 }, small, raw::max_block_size }) {
    for (auto count : { std::size_t{ 0 }, block - 1, block, block + 1, block * 2 }) {
      std::string const plain(count, 'A');
      std::istringstream input(plain);
      auto source = std::ranges::subrange(std::istreambuf_iterator<char>(input), std::istreambuf_iterator<char>{});
      bytes wire;
      auto const stats = checked_stats(dacoexec::test::write_stream(
        source, std::back_inserter(wire), wrapped::encode_options{ .block_size_ = block }));
      CHECK(stats.input_bytes_ == count);
      CHECK(stats.output_bytes_ == wire.size());
      CHECK(stats.blocks_ == std::max(std::size_t{ 1 }, (count + block - 1) / block));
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
        CHECK(read.blocks_ == stats.blocks_);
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

TEST_CASE("zlib validates options before I/O, propagates client failures and publishes before checksum validation",
  "[zlib]")
{
  constexpr std::string_view plain = "late checksum";
  auto broken = plain | std::views::transform([](char) -> char { throw std::logic_error("source"); });
  for (auto size : { std::size_t{ 0 }, raw::max_block_size + 1 }) {
    CHECK(dacoexec::test::field_error(
            dacoexec::test::write_stream(broken, throwing_sink{}, wrapped::encode_options{ .block_size_ = size }))
          == errc::invalid_argument);
  }
  CHECK_THROWS_AS(dacoexec::test::encode_bytes<wrapped::encode_options>(broken), std::logic_error);
  CHECK_THROWS_AS(dacoexec::test::valid_stream<decoder>(broken), std::logic_error);
  CHECK_THROWS_AS(dacoexec::test::write_stream(plain, throwing_sink{}, wrapped::encode_options{}), std::logic_error);
  auto wire = dacoexec::test::encode_bytes<wrapped::encode_options>(plain);
  CHECK_THROWS_AS(read_stream<decoder>(wire, throwing_sink{}), std::logic_error);
  wire.back() ^= std::byte{ 1 };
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
