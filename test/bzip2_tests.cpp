#include "error_test_utils.hpp"
#include <algorithm>
#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers.hpp>
#include <cstddef>
#include <cstdint>
#include <dacoexec/detail/bzip2/block.hpp>
#include <dacoexec/detail/bzip2/symbols.hpp>
#include <dacoexec/detail/io/output_sink.hpp>
#include <dacoexec/error.hpp>
#include <iterator>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace {
namespace impl = dacoexec::detail::bzip2;
using bytes = std::vector<std::byte>;
using dacoexec::detail::io::iterator_sink;
using dacoexec::errc;
using dacoexec::exception;
using dacoexec::test::error_is;
}// namespace

// NOLINTBEGIN(cppcoreguidelines-avoid-magic-numbers,readability-magic-numbers) bzip2 bit offsets and boundary cases.
TEST_CASE("bzip2 first RLE splits only between records and checks limits before publication", "[bzip2]")
{
  impl::block_crc crc;
  for (char const value : std::string_view("123456789")) { crc.append(static_cast<std::byte>(value), 1); }
  CHECK(crc.value() == 0xfc891918U);
  CHECK(impl::combine(0x80000001, 7) == 4);
  for (auto count : { 1U, 2U, 3U, 4U, 5U, 254U, 255U, 256U, 510U }) {
    std::string source(count, 'A');
    bytes plain;
    iterator_sink sink(std::back_inserter(plain));
    std::size_t blocks = 0;
    auto const total =
      impl::split_blocks(source, 5, [&](std::span<std::byte const> block, std::uint32_t checksum) -> void {
        ++blocks;
        REQUIRE(block.size() <= 5);
        if (block.size() == 5) { CHECK(block.back() == static_cast<std::byte>(std::min(count, 255U) - 4)); }
        auto const size = std::min(count - plain.size(), impl::max_run);
        CHECK_THROWS_MATCHES(
          impl::publish(block, checksum, sink, size - 1), exception, error_is(errc::output_limit_exceeded));
        CHECK_THROWS_MATCHES(
          impl::publish(block, checksum ^ 1U, sink, size), exception, error_is(errc::checksum_mismatch));
        CHECK(impl::publish(block, checksum, sink, size) == size);
      });
    CHECK(blocks == (count + 254) / 255);
    CHECK(total == count);
    CHECK(std::ranges::equal(plain, std::as_bytes(std::span(source))));
  }
  CHECK_THROWS_MATCHES(
    impl::visit_runs(bytes(4), [](std::byte, std::size_t) -> void {}), exception, error_is(errc::invalid_payload));
}

TEST_CASE("bzip2 dense MTF uses bijective zero runs and shifted ranks", "[bzip2]")
{
  impl::byte_map used;
  used.set('A').set('Z');
  impl::alphabet const table(used);
  std::string_view const last = "AAAAAZZZAA";
  auto const data = std::as_bytes(std::span(last));
  auto const symbols = impl::encode_symbols(data, table);
  CHECK(symbols == impl::symbols{ 0, 1, 2, 1, 2, 0, 3 });
  auto const decode = [&](std::size_t limit) -> bytes {
    std::size_t index = 0;
    return impl::decode_symbols([&]() -> unsigned { return symbols.at(index++); }, table, limit);
  };
  CHECK(std::ranges::equal(decode(data.size()), data));
  CHECK_THROWS_MATCHES(decode(4), exception, error_is(errc::invalid_payload));
  CHECK_THROWS_MATCHES(decode(5), exception, error_is(errc::invalid_payload));
  CHECK_THROWS_MATCHES(impl::decode_symbols([]() -> unsigned { return impl::run_b; }, table, 900000),
    exception,
    error_is(errc::invalid_payload));
}

// NOLINTEND(cppcoreguidelines-avoid-magic-numbers,readability-magic-numbers)
