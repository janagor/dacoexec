#include "error_test_utils.hpp"
#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers.hpp>
#include <cstddef>
#include <cstdint>
#include <dacoexec/error.hpp>
#include <dacoexec/packing.hpp>
#include <limits>
#include <random>
#include <span>
#include <vector>

namespace {
namespace packing = dacoexec::packing;
using dacoexec::errc;
using dacoexec::exception;
using dacoexec::test::error_is;
using words = std::vector<std::uint64_t>;
using bytes = std::vector<std::byte>;
constexpr auto maximum = std::numeric_limits<std::uint64_t>::max();

auto reference_pack(words const &values, std::size_t width) -> bytes
{
  bytes result;
  std::size_t offset = 0;
  for (auto value : values) {
    for (std::size_t bit = 0; bit < width; ++bit, ++offset) {
      if (offset % 8 == 0) { result.emplace_back(); }
      if (((value >> bit) & 1U) != 0) { result.back() |= std::byte{ 1 } << (offset % 8); }
    }
  }
  return result;
}
}// namespace

// NOLINTBEGIN(readability-magic-numbers,cppcoreguidelines-avoid-magic-numbers) Wire boundary examples.
TEST_CASE("Packed fields cross bytes and words at every width", "[packing]")
{
  std::mt19937_64 random(291);
  for (std::size_t width = 0; width <= 64; ++width) {
    auto const mask = width == 64 ? maximum : (std::uint64_t{ 1 } << width) - 1;
    words values{ 0, mask };
    for (int i = 0; i < 127; ++i) { values.push_back(random() & mask); }
    auto const expected = reference_pack(values, width);
    CHECK(packing::pack(values, width) == expected);
    CHECK(packing::unpack(expected, width, values.size()) == values);
    if (width < 64) {
      values.back() = mask + 1;
      CHECK_THROWS_MATCHES(packing::pack(values, width), exception, error_is(errc::invalid_argument));
    }
  }
  CHECK(packing::pack({}, 64).empty());
  CHECK(packing::unpack({}, 0, 0, { 0, 0 }).empty());
}

TEST_CASE("Packed fields require exact extents and bounded counts even without bytes", "[packing]")
{
  bytes const block{ std::byte{ 7 } };
  CHECK_THROWS_MATCHES(packing::pack({}, 65), exception, error_is(errc::invalid_argument));
  CHECK_THROWS_MATCHES(packing::unpack({}, 65, 0), exception, error_is(errc::invalid_argument));
  CHECK_THROWS_MATCHES(packing::unpack(block, 2, 1), exception, error_is(errc::invalid_payload));
  CHECK_THROWS_MATCHES(packing::unpack(block, 0, 1), exception, error_is(errc::invalid_payload));
  CHECK_THROWS_MATCHES(packing::unpack(block, 3, 3), exception, error_is(errc::truncated_input));
  CHECK_THROWS_MATCHES(packing::unpack(block, 3, 1, { 0, 1 }), exception, error_is(errc::capacity_exceeded));
  CHECK_THROWS_MATCHES(packing::unpack({}, 0, 1, { 0, 0 }), exception, error_is(errc::output_limit_exceeded));
  CHECK(packing::unpack({}, 0, 1, { 0, 1 }) == words{ 0 });
  CHECK(packing::unpack(block, 3, 1, { 1, 2 }) == words{ 7 });
  constexpr auto huge = std::numeric_limits<std::size_t>::max();
  CHECK_THROWS_MATCHES(packing::unpack({}, 0, huge), exception, error_is(errc::output_limit_exceeded));
  CHECK_THROWS_MATCHES(packing::unpack({}, 64, huge, { 0, huge }), exception, error_is(errc::numeric_overflow));
}

TEST_CASE("Frames store a little-endian minimum and the smallest width per 128 words", "[packing]")
{
  CHECK(packing::encode_for({}).empty());
  CHECK(packing::decode_for({}, 0, { 0, 0 }).empty());
  for (auto count : { 1U, 127U, 128U, 129U, 256U, 257U }) {
    words values(count, maximum);
    bytes expected;
    for (unsigned index = 0; index < count; index += 128) {
      expected.insert(expected.end(), 8, std::byte{ 255 });
      expected.emplace_back();
    }
    CHECK(packing::encode_for(values) == expected);
    CHECK(packing::decode_for(expected, count) == values);
    values.front() = 0;
    CHECK(packing::decode_for(packing::encode_for(values), count) == values);
  }
  words const values{ 259, 257, 260 };
  bytes const expected{ std::byte{ 1 }, std::byte{ 1 }, {}, {}, {}, {}, {}, {}, std::byte{ 2 }, std::byte{ 0x32 } };
  CHECK(packing::encode_for(values) == expected);
  CHECK(packing::decode_for(expected, 3) == values);
  for (std::size_t n = 0; n < expected.size(); ++n) {
    CHECK_THROWS_MATCHES(
      packing::decode_for(std::span(expected).first(n), 3), exception, error_is(errc::truncated_input));
  }
}

TEST_CASE("Frames reject invalid metadata, padding and reconstruction overflow", "[packing]")
{
  auto wire = packing::encode_for(words{ maximum - 1, maximum });
  CHECK_THROWS_MATCHES(
    packing::decode_for(wire, 2, { wire.size(), 1 }), exception, error_is(errc::output_limit_exceeded));
  CHECK_THROWS_MATCHES(
    packing::decode_for(wire, 2, { wire.size() - 1, 2 }), exception, error_is(errc::capacity_exceeded));
  wire.front() = std::byte{ 255 };
  CHECK_THROWS_MATCHES(packing::decode_for(wire, 2), exception, error_is(errc::numeric_overflow));
  wire.front() = std::byte{};
  for (auto field : { 0, 3, 6 }) {
    wire.back() = static_cast<std::byte>(field);
    CHECK_THROWS_MATCHES(packing::decode_for(wire, 2), exception, error_is(errc::invalid_payload));
  }
  wire.at(8) = std::byte{ 65 };
  CHECK_THROWS_MATCHES(packing::decode_for(wire, 2), exception, error_is(errc::invalid_payload));
  CHECK_THROWS_MATCHES(packing::decode_for(wire, 0), exception, error_is(errc::invalid_payload));
}

// NOLINTEND(readability-magic-numbers,cppcoreguidelines-avoid-magic-numbers)
