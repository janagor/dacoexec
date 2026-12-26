#include "error_test_utils.hpp"
#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers.hpp>
#include <cstddef>
#include <cstdint>
#include <dacoexec/detail/packing/simple8b.hpp>
#include <dacoexec/error.hpp>
#include <dacoexec/packing.hpp>
#include <filesystem>
#include <fstream>
#include <limits>
#include <random>
#include <span>
#include <string_view>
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
      if (offset % std::numeric_limits<unsigned char>::digits == 0) { result.emplace_back(); }
      if (((value >> bit) & 1U) != 0) {
        result.back() |= std::byte{ 1 } << (offset % std::numeric_limits<unsigned char>::digits);
      }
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
    words restored(values.size());
    REQUIRE(dacoexec::detail::packing::read_block(expected, restored, width).has_value());
    CHECK(restored == values);
    CHECK(packing::pack(values, width) == expected);
    CHECK(packing::unpack(expected, width, values.size()) == values);
    if (width < 64) {
      values.back() = mask + 1;
      CHECK_THROWS_MATCHES(packing::pack(values, width), exception, error_is(errc::invalid_argument));
    }
  }
  for (std::size_t cut = 0; cut < sizeof(maximum); ++cut) {
    CHECK_THROWS_MATCHES(packing::unpack(bytes(cut), 64, 1), exception, error_is(errc::truncated_input));
  }
  CHECK(packing::pack({}, 64).empty());
  CHECK(packing::unpack({}, 0, 0, { 0, 0 }).empty());
}

TEST_CASE("Packed fields require exact extents and bounded counts even without bytes", "[packing]")
{
  bytes const block{ std::byte{ 7 } };
  words restored(1);
  auto const nonzero = dacoexec::detail::packing::read_block(block, restored, 2);
  REQUIRE(nonzero.error_if());
  CHECK(*nonzero.error_if() == dacoexec::failure{ errc::invalid_payload, dacoexec::field::padding, 2 });
  auto const missing = dacoexec::detail::packing::read_block(block, restored, 9);
  REQUIRE(missing.error_if());
  CHECK(*missing.error_if() == dacoexec::failure{ errc::truncated_input, dacoexec::field::body, 8 });
  CHECK_THROWS_MATCHES(packing::pack({}, 65), exception, error_is(errc::invalid_argument));
  CHECK_THROWS_MATCHES(packing::unpack({}, 65, 0), exception, error_is(errc::invalid_argument));
  CHECK_THROWS_MATCHES(packing::unpack(block, 2, 1), exception, error_is(errc::invalid_payload));
  CHECK_THROWS_MATCHES(packing::unpack(block, 0, 1), exception, error_is(errc::invalid_payload));
  CHECK_THROWS_MATCHES(packing::unpack(block, 3, 3), exception, error_is(errc::truncated_input));
  CHECK_THROWS_MATCHES(packing::unpack(block, 3, 1, { 0, 1 }), exception, error_is(errc::capacity_exceeded));
  CHECK_THROWS_MATCHES(packing::unpack({}, 0, 1, { 0, 0 }), exception, error_is(errc::output_limit_exceeded));
  CHECK(packing::unpack({}, 0, 1, { 0, 1 }) == words{ 0 });
  CHECK(packing::unpack({}, 0, packing::default_word_count).size() == packing::default_word_count);
  CHECK_THROWS_MATCHES(
    packing::unpack({}, 0, packing::default_word_count + 1), exception, error_is(errc::output_limit_exceeded));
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
    words restored(count);
    REQUIRE(dacoexec::detail::packing::read_frames(expected, restored).has_value());
    CHECK(restored == values);
    CHECK(packing::decode_for(expected, count) == values);
    values.front() = 0;
    CHECK(packing::decode_for(packing::encode_for(values), count) == values);
  }
  words const values{ 259, 257, 260 };
  bytes const expected{ std::byte{ 1 }, std::byte{ 1 }, {}, {}, {}, {}, {}, {}, std::byte{ 2 }, std::byte{ 0x32 } };
  CHECK(packing::encode_for(values) == expected);
  CHECK(packing::decode_for(expected, 3) == values);
  for (std::size_t cut = 0; cut < expected.size(); ++cut) {
    CHECK_THROWS_MATCHES(
      packing::decode_for(std::span(expected).first(cut), 3), exception, error_is(errc::truncated_input));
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
  words restored(2);
  auto const invalid = dacoexec::detail::packing::read_frames(wire, restored);
  REQUIRE(invalid.error_if());
  CHECK(*invalid.error_if() == dacoexec::failure{ errc::invalid_payload, dacoexec::field::code_length, 64 });
  CHECK_THROWS_MATCHES(packing::decode_for(wire, 0), exception, error_is(errc::invalid_payload));
}

TEST_CASE("All Simple-8b selectors match InfluxDB numeric words before serialization", "[packing]")
{
  std::ifstream file(std::filesystem::path(DACOEXEC_FIXTURE_DIR) / "packing" / "selectors.txt");
  REQUIRE(file.is_open());
  for (std::size_t selector = 0; selector < 16; ++selector) {
    std::size_t count{};
    file >> count;
    REQUIRE(count <= 240);
    words values(count);
    for (auto &value : values) { file >> value; }
    std::size_t groups{};
    std::uint64_t expected{};
    file >> groups >> expected;
    REQUIRE(file.good());
    REQUIRE(groups == 1);
    REQUIRE((expected >> 60U) == selector);
    std::span<std::uint64_t const> remaining(values);
    CHECK(dacoexec::detail::packing::next_word(remaining) == expected);
    CHECK(remaining.empty());
    auto const wire = reference_pack({ expected }, 64);
    CHECK(packing::encode_simple8b(values) == wire);
    words restored(count);
    REQUIRE(dacoexec::detail::packing::read_groups(wire, restored).has_value());
    CHECK(restored == values);
    CHECK(packing::decode_simple8b(wire, count) == values);
  }
  words mixed(360, 1);
  mixed.push_back(2);
  auto const wire = reference_pack({ 0, std::uint64_t{ 1 } << 60U, (std::uint64_t{ 15 } << 60U) + 2 }, 64);
  CHECK(packing::encode_simple8b(mixed) == wire);
  CHECK(packing::decode_simple8b(wire, mixed.size()) == mixed);
}

TEST_CASE("Simple-8b checks counts, implicit runs, field range and unused bits", "[packing]")
{
  CHECK(packing::encode_simple8b({}).empty());
  CHECK(packing::decode_simple8b({}, 0, { 0, 0 }).empty());
  CHECK_THROWS_MATCHES(
    packing::encode_simple8b(words{ 0, std::uint64_t{ 1 } << 60U }), exception, error_is(errc::invalid_argument));
  bytes wire(8);
  for (std::size_t cut = 0; cut < wire.size(); ++cut) {
    CHECK_THROWS_MATCHES(
      packing::decode_simple8b(std::span(wire).first(cut), 240), exception, error_is(errc::truncated_input));
  }
  words small(239);
  auto const extra = dacoexec::detail::packing::read_groups(wire, small);
  REQUIRE(extra.error_if());
  CHECK(*extra.error_if() == dacoexec::failure{ errc::invalid_payload, dacoexec::field::selector, 60 });
  CHECK_THROWS_MATCHES(packing::decode_simple8b(wire, 239), exception, error_is(errc::invalid_payload));
  CHECK_THROWS_MATCHES(packing::decode_simple8b(wire, 241), exception, error_is(errc::truncated_input));
  CHECK_THROWS_MATCHES(
    packing::decode_simple8b(wire, 240, { 8, 239 }), exception, error_is(errc::output_limit_exceeded));
  CHECK_THROWS_MATCHES(packing::decode_simple8b(wire, 240, { 7, 240 }), exception, error_is(errc::capacity_exceeded));
  CHECK(packing::decode_simple8b(wire, 240, { 8, 240 }) == words(240, 1));
  wire.front() = std::byte{ 1 };
  CHECK_THROWS_MATCHES(packing::decode_simple8b(wire, 240), exception, error_is(errc::invalid_payload));
  wire.back() = std::byte{ 0x10 };
  CHECK_THROWS_MATCHES(packing::decode_simple8b(wire, 120), exception, error_is(errc::invalid_payload));
  wire.back() = std::byte{ 0x81 };
  CHECK_THROWS_MATCHES(packing::decode_simple8b(wire, 8), exception, error_is(errc::invalid_payload));
  wire.back() = std::byte{ 0x91 };
  CHECK_THROWS_MATCHES(packing::decode_simple8b(wire, 7), exception, error_is(errc::invalid_payload));
}

TEST_CASE("Packed integer profiles accept varied data at exact and relaxed limits", "[packing]")
{
  words values(256);
  for (std::size_t i = 0; i < values.size(); ++i) { values.at(i) = i; }
  values.insert(values.end(), 240, 1);
  for (auto letter : std::string_view("abababab packed integer text")) {
    values.push_back(static_cast<unsigned char>(letter));
  }
  auto const fixed = packing::pack(values, 8);
  auto const frames = packing::encode_for(values);
  auto const simple = packing::encode_simple8b(values);
  CHECK(fixed == reference_pack(values, 8));
  for (auto slack : { 0U, 1U }) {
    auto const cap = values.size() + slack;
    CHECK(packing::unpack(fixed, 8, values.size(), { fixed.size() + slack, cap }) == values);
    CHECK(packing::decode_for(frames, values.size(), { frames.size() + slack, cap }) == values);
    CHECK(packing::decode_simple8b(simple, values.size(), { simple.size() + slack, cap }) == values);
  }
  CHECK_THROWS_MATCHES(packing::unpack(fixed, 8, values.size(), { fixed.size(), values.size() - 1 }),
    exception,
    error_is(errc::output_limit_exceeded));
  CHECK_THROWS_MATCHES(packing::decode_for(frames, values.size(), { frames.size(), values.size() - 1 }),
    exception,
    error_is(errc::output_limit_exceeded));
  CHECK_THROWS_MATCHES(packing::decode_simple8b(simple, values.size(), { simple.size(), values.size() - 1 }),
    exception,
    error_is(errc::output_limit_exceeded));
}

// NOLINTEND(readability-magic-numbers,cppcoreguidelines-avoid-magic-numbers)
