#include "error_test_utils.hpp"
#include <algorithm>
#include <array>
#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers.hpp>
#include <cstddef>
#include <cstdint>
#include <dacoexec/detail/deflate/bits.hpp>
#include <dacoexec/detail/deflate/encode.hpp>
#include <dacoexec/detail/io/output_sink.hpp>
#include <dacoexec/detail/lz77/matcher.hpp>
#include <dacoexec/detail/zlib/stream.hpp>
#include <dacoexec/error.hpp>
#include <initializer_list>
#include <iterator>
#include <span>
#include <string_view>
#include <vector>

namespace {
namespace impl = dacoexec::detail::zlib;
namespace raw = dacoexec::detail::deflate;
using bytes = std::vector<std::byte>;
using dacoexec::detail::io::iterator_sink;
using dacoexec::errc;
using dacoexec::exception;
using dacoexec::test::error_is;

auto unpack(std::span<std::byte const> encoded) -> bytes
{
  bytes plain;
  iterator_sink sink(std::back_inserter(plain));
  auto const stats = impl::decode(encoded, sink, UINT64_MAX);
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
  auto const stats = impl::encode(text, sink, raw::max_block_size);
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
    CHECK_THROWS_MATCHES(unpack(std::span(encoded).first(cut)), exception, error_is(errc::truncated_input));
  }
  auto twice = encoded;
  twice.insert(twice.end(), encoded.begin(), encoded.end());
  CHECK_THROWS_MATCHES(unpack(twice), exception, error_is(errc::invalid_payload));
  encoded.back() ^= std::byte{ 1 };
  CHECK_THROWS_MATCHES(unpack(encoded), exception, error_is(errc::checksum_mismatch));
}

TEST_CASE("zlib distinguishes malformed and unsupported headers from corrupt blocks", "[zlib]")
{
  auto const reject = [](std::initializer_list<unsigned char> data, errc code) -> void {
    CHECK_THROWS_MATCHES(unpack(std::as_bytes(std::span(data))), exception, error_is(code));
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
    raw::write_stored(output, prefix, false);
    std::array const tokens{ dacoexec::detail::lz77::token{ .length_ = length, .distance_ = distance } };
    raw::write_fixed(output, tokens, true);
    output.align();
    encoded.insert(encoded.end(), { std::byte{ 1 }, std::byte{ 4 }, std::byte{}, std::byte{ 1 } });
    bytes const expected(prefix.size() + length);
    if (distance == window) {
      CHECK(unpack(encoded) == expected);
    } else {
      CHECK_THROWS_MATCHES(unpack(encoded), exception, error_is(errc::invalid_payload));
    }
    std::ranges::copy(larger, encoded.begin());
    CHECK(unpack(encoded) == expected);
  }
}
