#include "support/encode_cases.hpp"
#include "support/lz_cases.hpp"
#include "support/lz_contract.hpp"
#include <algorithm>
#include <catch2/catch_test_macros.hpp>
#include <cstddef>
#include <dacoexec/detail/lz/encode_block.hpp>
#include <dacoexec/detail/snappy/block.hpp>
#include <dacoexec/detail/snappy/input_block.hpp>
#include <dacoexec/detail/snappy/prefix.hpp>
#include <dacoexec/error.hpp>
#include <dacoexec/result.hpp>
#include <dacoexec/snappy.hpp>
#include <dacoexec/snappy_decoder.hpp>
#include <initializer_list>
#include <random>
#include <span>
#include <vector>

namespace {
auto decode_raw(std::vector<std::byte> const &body, std::size_t limit) -> std::vector<std::byte>
{ return dacoexec::test::valid_lz<dacoexec::snappy::block_decoder>(body, { .max_output_bytes_ = limit }); }
namespace raw = dacoexec::detail::snappy;
using bytes = std::vector<std::byte>;
using dacoexec::errc;

auto wire(std::initializer_list<unsigned> values) -> bytes
{
  bytes result;
  for (auto value : values) { result.push_back(static_cast<std::byte>(value)); }
  return result;
}
}// namespace

// Exact wire examples and boundary values.
// NOLINTBEGIN(cppcoreguidelines-avoid-magic-numbers,readability-magic-numbers)
TEST_CASE("Snappy collection stops after one excess byte at the smaller input limit", "[snappy]")
{
  static_assert(raw::max_plain_size == 0xffffffffU);
  // Model the uint32 boundary with a smaller format limit after one full page.
  constexpr std::size_t limit = 4098;
  auto const check = [](std::size_t configured, std::size_t amount, std::size_t expected) {
    std::size_t consumed = 0;
    std::size_t written = 0;
    auto read = [&](std::span<std::byte> page) -> dacoexec::read_result {
      auto const count = std::min(amount - consumed, page.size());
      consumed += count;
      std::ranges::fill(page.first(count), std::byte{ 'A' });
      return { .count_ = count, .final_ = count == 0 };
    };
    auto write = [&](std::span<std::byte const> data) -> dacoexec::write_result {
      written += data.size();
      return { .accepted_ = data.size() };
    };
    dacoexec::snappy::block_encode_options const options{ .max_input_bytes_ = configured };
    auto const status = dacoexec::detail::lz::encode_block(read, write, options, {}, raw::pack, limit);
    CHECK(consumed == expected);
    CHECK((written != 0) == status.has_value());
    return status;
  };
  auto const exact = check(2 * limit, limit, limit);
  REQUIRE(exact.value_if());
  CHECK(exact.value_if()->status_ == dacoexec::encode_status::complete);
  auto const excess = check(2 * limit, 2 * limit, limit + 1);
  REQUIRE(excess.error_if());
  CHECK(*excess.error_if() == dacoexec::failure{ errc::capacity_exceeded, dacoexec::field::plain_size });
  auto const smaller = check(limit - 1, 2 * limit, limit);
  REQUIRE(smaller.error_if());
  CHECK(*smaller.error_if() == dacoexec::failure{ errc::input_limit_exceeded, dacoexec::field::input });
}

TEST_CASE("Snappy raw lengths and all copy tags", "[snappy]")
{
  dacoexec::test::check_raw_block_limit<dacoexec::snappy::block_decoder>(
    wire({ 5, 0, 65, 1, 1 }), dacoexec::field::plain_size, bytes(5, std::byte{ 65 }));
  for (auto count : { 0U, 127U, 128U, 16383U, 16384U, 0xffffffffU }) {
    bytes prefix;
    raw::write_size(prefix, count);
    raw::length_prefix parsed;
    for (auto byte : prefix) {
      REQUIRE_FALSE(parsed.complete_);
      REQUIRE(parsed.append(std::to_integer<unsigned>(byte), 0).has_value());
    }
    REQUIRE(parsed.complete_);
    CHECK(parsed.value_ == count);
    if (prefix.size() > 1) { CHECK(prefix.back() != std::byte{}); }
  }
  CHECK(dacoexec::test::encode_bytes<dacoexec::snappy::block_encode_options>(bytes{}) == wire({ 0 }));
  CHECK(decode_raw(wire({ 128, 128, 128, 128, 0 }), 0).empty());
  CHECK(decode_raw(wire({ 5, 0, 65, 1, 1 }), 5) == bytes(5, std::byte{ 65 }));
  CHECK(decode_raw(wire({ 5, 0, 65, 14, 1, 0 }), 5) == bytes(5, std::byte{ 65 }));
  CHECK(decode_raw(wire({ 5, 0, 65, 15, 1, 0, 0, 0 }), 5) == bytes(5, std::byte{ 65 }));
  CHECK(dacoexec::test::encode_bytes<dacoexec::snappy::block_encode_options>(bytes(5, std::byte{ 65 }))
        == wire({ 5, 0, 65, 1, 1 }));
  auto const exact = [](std::size_t count, bytes expected) -> void {
    bytes plain(count);
    std::mt19937 engine;
    for (auto &byte : plain) { byte = static_cast<std::byte>(engine() % 256); }
    expected.insert(expected.end(), plain.begin(), plain.end());
    CHECK(dacoexec::test::encode_bytes<dacoexec::snappy::block_encode_options>(plain) == expected);
    bytes candidate(1);
    REQUIRE(raw::pack(plain, candidate).has_value());
    CHECK(candidate == expected);
    CHECK(decode_raw(expected, count) == plain);
  };
  exact(60, wire({ 60, 236 }));
  exact(61, wire({ 61, 240, 60 }));
  exact(256, wire({ 128, 2, 240, 255 }));
  exact(257, wire({ 129, 2, 244, 0, 1 }));
  // Accept extended literal widths even when a shorter width was sufficient.
  CHECK(decode_raw(wire({ 1, 248, 0, 0, 0, 65 }), 1) == bytes(1, std::byte{ 65 }));
  CHECK(decode_raw(wire({ 1, 252, 0, 0, 0, 0, 65 }), 1) == bytes(1, std::byte{ 65 }));
  bytes distant(70000);
  auto const marker = wire({ 10, 11, 12, 13, 14, 15, 16, 17 });
  distant.insert(distant.begin(), marker.begin(), marker.end());
  distant.insert(distant.end(), marker.begin(), marker.end());
  auto const encoded = dacoexec::test::encode_bytes<dacoexec::snappy::block_encode_options>(distant);
  auto const wide = wire({ 31, 120, 17, 1, 0 });
  REQUIRE(encoded.size() >= wide.size());
  CHECK(std::ranges::equal(std::span(encoded).last(wide.size()), wide));
  CHECK(decode_raw(encoded, distant.size()) == distant);
  auto far = wire({ 129, 128, 4, 244, 255, 255 });
  far.resize(far.size() + 65536);
  far.at(6) = std::byte{ 42 };
  far.insert(far.end(), { std::byte{ 3 }, std::byte{}, std::byte{}, std::byte{ 1 }, std::byte{} });
  CHECK(decode_raw(far, 65537).back() == std::byte{ 42 });
  auto high = wire({ 132, 2, 240, 255 });
  high.resize(high.size() + 256);
  high.push_back(std::byte{ 33 });
  high.push_back(std::byte{});
  CHECK(decode_raw(high, 260) == bytes(260));
}

TEST_CASE("Snappy rejects malformed prefixes, literals and copies", "[snappy]")
{
  auto const reject = [](bytes const &data, errc code = errc::invalid_payload) -> void {
    CHECK(dacoexec::test::lz_error<dacoexec::snappy::block_decoder>(data, { .max_output_bytes_ = 1024 }) == code);
  };
  reject(wire({ 128, 128, 128, 128, 16 }));
  reject(wire({ 128, 128, 128, 128, 128 }));
  reject(wire({ 255, 255, 255, 255, 15 }), errc::output_limit_exceeded);
  reject(wire({ 0, 0 }));
  reject(wire({ 1, 252, 255, 255, 255, 255 }));
  reject(wire({ 4, 1, 0 }));
  reject(wire({ 4, 1, 1 }));
  reject(wire({ 5, 0, 0, 1, 0 }));
  reject(wire({ 5, 0, 0, 1, 2 }));
  reject(wire({ 4, 0, 0, 1, 1 }));
  reject(wire({ 1, 240 }), errc::truncated_input);
  auto const data = wire({ 5, 0, 65, 15, 1, 0, 0, 0 });
  for (std::size_t cut = 0; cut < data.size(); ++cut) {
    reject(bytes(data.begin(), data.begin() + static_cast<std::ptrdiff_t>(cut)), errc::truncated_input);
  }
}

// NOLINTEND(cppcoreguidelines-avoid-magic-numbers,readability-magic-numbers)
TEST_CASE("Snappy five-byte prefix accepts redundant groups and rejects excess bits", "[snappy]")
{
  for (unsigned high = 0; high <= 255; ++high) {
    raw::length_prefix prefix;
    auto encoded = wire({ 128, 128, 128, 128, high });
    raw::block bytes_view(encoded);
    for (auto value : bytes_view.first(4)) {
      REQUIRE(prefix.append(std::to_integer<unsigned>(value), 0).has_value());
      REQUIRE_FALSE(prefix.complete_);
    }
    auto const last = prefix.append(high, 0);
    if (high < 16) {
      REQUIRE(last.has_value());
      CHECK(prefix.complete_);
      CHECK(prefix.value_ == (high << 28U));
    } else {
      REQUIRE(last.error_if());
      CHECK(last.error_if()->code_ == errc::invalid_payload);
    }
  }
}

TEST_CASE("Snappy incremental tags split extended literals and all offset widths", "[snappy]")
{
  for (auto const &encoded :
    { wire({ 5, 248, 0, 0, 0, 65, 1, 1 }), wire({ 5, 0, 65, 14, 1, 0 }), wire({ 5, 0, 65, 15, 1, 0, 0, 0 }) }) {
    constexpr std::size_t size = 5;
    dacoexec::snappy::block_decoder decoder;
    bytes scratch(size), output(size);
    for (std::size_t split = 0; split <= encoded.size(); ++split) {
      REQUIRE(decoder.reset({ .max_output_bytes_ = size }, scratch).has_value());
      auto const first = decoder.step(std::span(encoded).first(split), false, {}, 32);
      REQUIRE(first.value_if());
      CHECK(*first.value_if() == dacoexec::step_status::need_input);
      auto const last = decoder.step(std::span(encoded).subspan(split), true, output, 32);
      REQUIRE(last.value_if());
      REQUIRE(*last.value_if() == dacoexec::step_status::done);
      CHECK(output == bytes(size, std::byte{ 65 }));
    }
  }
}
