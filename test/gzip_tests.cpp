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
