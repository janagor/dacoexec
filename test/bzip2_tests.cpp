#include "error_test_utils.hpp"
#include <algorithm>
#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers.hpp>
#include <cstddef>
#include <cstdint>
#include <dacoexec/detail/bzip2/block.hpp>
#include <dacoexec/detail/bzip2/decode.hpp>
#include <dacoexec/detail/bzip2/encode.hpp>
#include <dacoexec/detail/bzip2/symbols.hpp>
#include <dacoexec/detail/io/output_sink.hpp>
#include <dacoexec/error.hpp>
#include <filesystem>
#include <fstream>
#include <ios>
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

namespace {
auto fixture(std::string const &name) -> bytes
{
  std::ifstream file(std::filesystem::path(DACOEXEC_FIXTURE_DIR) / "bzip2" / (name + ".bz2"), std::ios::binary);
  REQUIRE(file);
  std::string const wire(std::istreambuf_iterator<char>{ file }, {});
  auto const data = std::as_bytes(std::span(wire));
  return { data.begin(), data.end() };
}

auto decode_fixture(bytes const &wire, std::uint64_t blocks) -> bytes
{
  bytes plain;
  iterator_sink sink(std::back_inserter(plain));
  auto const stats = impl::decode(wire, sink, UINT64_MAX);
  CHECK(stats.input_bytes_ == wire.size());
  CHECK(stats.output_bytes_ == plain.size());
  CHECK(stats.frames_ == blocks);
  return plain;
}
}// namespace

TEST_CASE("bzip2 decodes pinned reference levels, unaligned blocks, runs and members", "[bzip2]")
{
  CHECK(decode_fixture(fixture("empty"), 0).empty());
  CHECK(decode_fixture(fixture("single"), 1) == bytes{ std::byte{ 'A' } });
  CHECK(decode_fixture(fixture("concat"), 2) == bytes(2, std::byte{ 'A' }));
  CHECK(decode_fixture(fixture("runs"), 1) == bytes(255001, std::byte{ 'Z' }));
  bytes expected;
  for (unsigned i = 0; i < 210000; ++i) { expected.push_back(static_cast<std::byte>('a' + (i % 3))); }
  CHECK(decode_fixture(fixture("multi"), 3) == expected);
  expected.clear();
  for (unsigned i = 0; i < 1024; ++i) { expected.push_back(static_cast<std::byte>(i)); }
  for (unsigned level = 1; level <= 9; ++level) {
    CHECK(decode_fixture(fixture("level" + std::to_string(level)), 1) == expected);
  }
}

TEST_CASE("bzip2 validates the bit fields in the singleton trace and publishes verified blocks only", "[bzip2]")
{
  auto const member = fixture("single");
  auto const reject = [&](std::size_t bit, errc code = errc::invalid_payload, std::size_t prefix = 0) -> void {
    auto wire = member;
    wire.at(bit / 8) ^= static_cast<std::byte>(0x80U >> (bit % 8));
    bytes observed;
    iterator_sink sink(std::back_inserter(observed));
    CHECK_THROWS_MATCHES(impl::decode(wire, sink, UINT64_MAX), exception, error_is(code));
    CHECK(observed == bytes(prefix, std::byte{ 'A' }));
  };
  reject(0, errc::invalid_archive);
  reject(31, errc::invalid_archive);
  reject(32);
  reject(80, errc::checksum_mismatch);
  reject(112, errc::unsupported_coder);
  reject(113);
  reject(136);
  reject(141);
  reject(154);
  reject(170);
  reject(172);
  reject(186);
  reject(191);
  reject(194);
  reject(198);
  reject(208);
  reject(211, errc::invalid_payload, 1);
  reject(259, errc::checksum_mismatch, 1);
  reject(295, errc::invalid_payload, 1);
  for (std::size_t length = 0; length < member.size(); ++length) {
    auto wire = std::span(member).first(length);
    bytes observed;
    iterator_sink sink(std::back_inserter(observed));
    CHECK_THROWS_MATCHES(impl::decode(wire, sink, UINT64_MAX), exception, error_is(errc::truncated_input));
    CHECK(observed.size() == (length >= 27 ? 1 : 0));
  }
  auto wire = member;
  wire.at(23) |= std::byte{ 0x18 };// two leading ones for two groups
  CHECK_THROWS_MATCHES(decode_fixture(wire, 1), exception, error_is(errc::invalid_payload));
  wire = member;
  wire.at(24) |= std::byte{ 0x40 };// incomplete tree
  CHECK_THROWS_MATCHES(decode_fixture(wire, 1), exception, error_is(errc::invalid_payload));
}

namespace {
auto encode_fixture(std::size_t level, bytes const &plain, std::uint64_t blocks) -> bytes
{
  bytes wire;
  iterator_sink sink(std::back_inserter(wire));
  auto const stats = impl::encode(plain, sink, level);
  CHECK(stats.input_bytes_ == plain.size());
  CHECK(stats.output_bytes_ == wire.size());
  CHECK(stats.frames_ == blocks);
  REQUIRE(wire.size() >= 14);
  CHECK(wire.at(3) == static_cast<std::byte>('0' + level));
  CHECK(decode_fixture(wire, blocks) == plain);
  return wire;
}
}// namespace

TEST_CASE("bzip2 writer budgets post-RLE bytes and packs consecutive blocks without alignment", "[bzip2]")
{
  CHECK(encode_fixture(9, {}, 0) == fixture("empty"));
  for (auto size : { 99999U, 100000U, 100001U, 200000U, 200001U }) {
    bytes plain(size);
    for (std::size_t i = 0; i < plain.size(); ++i) { plain.at(i) = static_cast<std::byte>(i % 2); }
    auto const wire = encode_fixture(1, plain, (size + 99999) / 100000);
    CHECK(wire.size() < plain.size());
  }
  // 4-byte runs expand by one byte each. A full record must fit.
  bytes plain;
  for (unsigned i = 0; i < 20000; ++i) { plain.insert(plain.end(), 4, static_cast<std::byte>(i)); }
  static_cast<void>(encode_fixture(1, plain, 1));
  plain.insert(plain.begin(), std::byte{ 1 });
  static_cast<void>(encode_fixture(1, plain, 2));
  static_cast<void>(encode_fixture(1, bytes(200000, std::byte{ 0xff }), 1));
  bytes noise;
  std::uint32_t state = 42;
  for (std::size_t i = 0; i < 4096; ++i) {
    state = (state * 1664525U) + 1013904223U;
    noise.push_back(static_cast<std::byte>(state >> 24U));
  }
  for (std::size_t level = 1; level <= 9; ++level) { static_cast<void>(encode_fixture(level, noise, 1)); }
}

// NOLINTEND(cppcoreguidelines-avoid-magic-numbers,readability-magic-numbers)
