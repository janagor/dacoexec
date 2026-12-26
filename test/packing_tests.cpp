#include <catch2/catch_test_macros.hpp>
#include <cstddef>
#include <cstdint>
#include <dacoexec/detail/packing/simple8b.hpp>
#include <dacoexec/errc.hpp>
#include <dacoexec/packing.hpp>
#include <dacoexec/result.hpp>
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
using words = std::vector<std::uint64_t>;
using bytes = std::vector<std::byte>;
constexpr auto maximum = std::numeric_limits<std::uint64_t>::max();

template<class T> void reject(dacoexec::result<T> result, errc code)
{
  REQUIRE(result.error_if());
  CHECK(result.error_if()->code_ == code);
}

auto read_unpack(std::span<std::byte const> input,
  std::size_t width,
  std::size_t count,
  packing::decode_options options = {}) -> words
{
  words output(count);
  REQUIRE(packing::unpack(input, width, count, output, options).has_value());
  return output;
}

auto read_decode_for(std::span<std::byte const> input, std::size_t count, packing::decode_options options = {}) -> words
{
  words output(count);
  REQUIRE(packing::decode_for(input, count, output, options).has_value());
  return output;
}

auto read_decode_simple8b(std::span<std::byte const> input, std::size_t count, packing::decode_options options = {})
  -> words
{
  words output(count);
  REQUIRE(packing::decode_simple8b(input, count, output, options).has_value());
  return output;
}

auto make_pack(std::span<std::uint64_t const> input, std::size_t width) -> bytes
{
  bytes buffer(input.size_bytes());
  auto const written = packing::pack(input, width, buffer);
  REQUIRE(written.value_if());
  buffer.resize(*written.value_if());
  return buffer;
}

auto make_encode_for(std::span<std::uint64_t const> input) -> bytes
{
  constexpr std::size_t frame_header = 9;
  constexpr std::size_t words_per_frame = 128;
  auto const frames = (input.size() + words_per_frame - 1) / words_per_frame;
  bytes buffer(input.size_bytes() + (frame_header * frames));
  auto const written = packing::encode_for(input, buffer);
  REQUIRE(written.value_if());
  buffer.resize(*written.value_if());
  return buffer;
}

auto make_encode_simple8b(std::span<std::uint64_t const> input) -> bytes
{
  bytes buffer(input.size_bytes());
  auto const written = packing::encode_simple8b(input, buffer);
  REQUIRE(written.value_if());
  buffer.resize(*written.value_if());
  return buffer;
}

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
  words storage(241);
  std::mt19937_64 random(291);
  for (std::size_t width = 0; width <= 64; ++width) {
    auto const mask = width == 64 ? maximum : (std::uint64_t{ 1 } << width) - 1;
    words values{ 0, mask };
    for (int i = 0; i < 127; ++i) { values.push_back(random() & mask); }
    auto const expected = reference_pack(values, width);
    words restored(values.size());
    REQUIRE(packing::unpack(expected, width, restored.size(), restored).has_value());
    CHECK(restored == values);
    bytes buffer(expected.size(), std::byte{ 255 });
    auto const written = packing::pack(values, width, buffer);
    REQUIRE(written.value_if());
    CHECK(*written.value_if() == expected.size());
    CHECK(buffer == expected);
    if (!buffer.empty()) {
      reject(packing::pack(values, width, std::span(buffer).subspan(1)), errc::capacity_exceeded);
    }
    CHECK(make_pack(values, width) == expected);
    CHECK(read_unpack(expected, width, values.size()) == values);
    if (width < 64) {
      values.back() = mask + 1;
      reject(packing::pack(values, width, buffer), errc::invalid_argument);
    }
  }
  for (std::size_t cut = 0; cut < sizeof(maximum); ++cut) {
    reject(packing::unpack(bytes(cut), 64, 1, storage), errc::truncated_input);
  }
  CHECK(make_pack({}, 64).empty());
  CHECK(read_unpack({}, 0, 0, { 0, 0 }).empty());
}

TEST_CASE("Packed fields require exact extents and bounded counts even without bytes", "[packing]")
{
  words storage(241);
  bytes const block{ std::byte{ 7 } };
  words restored(1);
  auto const nonzero = packing::unpack(block, 2, 1, restored);
  REQUIRE(nonzero.error_if());
  CHECK(*nonzero.error_if() == dacoexec::failure{ errc::invalid_payload, dacoexec::field::padding, 2 });
  auto const missing = packing::unpack(block, 9, 1, restored);
  REQUIRE(missing.error_if());
  CHECK(*missing.error_if() == dacoexec::failure{ errc::truncated_input, dacoexec::field::body, 8 });
  reject(packing::pack({}, 65, {}), errc::invalid_argument);
  reject(packing::unpack({}, 65, 0, storage), errc::invalid_argument);
  reject(packing::unpack(block, 2, 1, storage), errc::invalid_payload);
  reject(packing::unpack(block, 0, 1, storage), errc::invalid_payload);
  reject(packing::unpack(block, 3, 3, storage), errc::truncated_input);
  reject(packing::unpack(block, 3, 1, storage, { .max_input_bytes_ = 0, .max_words_ = 1 }), errc::capacity_exceeded);
  reject(packing::unpack({}, 0, 1, storage, { .max_input_bytes_ = 0, .max_words_ = 0 }), errc::output_limit_exceeded);
  CHECK(read_unpack({}, 0, 1, { 0, 1 }) == words{ 0 });
  CHECK(read_unpack({}, 0, packing::default_word_count).size() == packing::default_word_count);
  reject(packing::unpack({}, 0, packing::default_word_count + 1, storage), errc::output_limit_exceeded);
  CHECK(read_unpack(block, 3, 1, { 1, 2 }) == words{ 7 });
  reject(packing::unpack(block, 3, 1, {}), errc::capacity_exceeded);
  reject(packing::decode_for({}, 1, {}), errc::capacity_exceeded);
  reject(packing::decode_simple8b({}, 1, {}), errc::capacity_exceeded);
  constexpr auto huge = std::numeric_limits<std::size_t>::max();
  reject(packing::unpack({}, 0, huge, storage), errc::output_limit_exceeded);
  reject(packing::unpack({}, 64, huge, storage, { .max_input_bytes_ = 0, .max_words_ = huge }), errc::numeric_overflow);
}

TEST_CASE("Frames store a little-endian minimum and the smallest width per 128 words", "[packing]")
{
  words storage(241);
  CHECK(make_encode_for({}).empty());
  CHECK(read_decode_for({}, 0, { 0, 0 }).empty());
  for (auto count : { 1U, 127U, 128U, 129U, 256U, 257U }) {
    words values(count, maximum);
    bytes expected;
    for (unsigned index = 0; index < count; index += 128) {
      expected.insert(expected.end(), 8, std::byte{ 255 });
      expected.emplace_back();
    }
    bytes buffer(expected.size());
    auto const written = packing::encode_for(values, buffer);
    REQUIRE(written.value_if());
    CHECK(*written.value_if() == expected.size());
    CHECK(buffer == expected);
    reject(packing::encode_for(values, std::span(buffer).subspan(1)), errc::capacity_exceeded);
    CHECK(make_encode_for(values) == expected);
    words restored(count);
    REQUIRE(packing::decode_for(expected, count, restored).has_value());
    CHECK(restored == values);
    CHECK(read_decode_for(expected, count) == values);
    values.front() = 0;
    CHECK(read_decode_for(make_encode_for(values), count) == values);
  }
  words const values{ 259, 257, 260 };
  bytes const expected{ std::byte{ 1 }, std::byte{ 1 }, {}, {}, {}, {}, {}, {}, std::byte{ 2 }, std::byte{ 0x32 } };
  CHECK(make_encode_for(values) == expected);
  CHECK(read_decode_for(expected, 3) == values);
  for (std::size_t cut = 0; cut < expected.size(); ++cut) {
    reject(packing::decode_for(std::span(expected).first(cut), 3, storage), errc::truncated_input);
  }
}

TEST_CASE("Frames reject invalid metadata, padding and reconstruction overflow", "[packing]")
{
  words storage(241);
  auto wire = make_encode_for(words{ maximum - 1, maximum });
  reject(packing::decode_for(wire, 2, storage, { .max_input_bytes_ = wire.size(), .max_words_ = 1 }),
    errc::output_limit_exceeded);
  reject(packing::decode_for(wire, 2, storage, { .max_input_bytes_ = wire.size() - 1, .max_words_ = 2 }),
    errc::capacity_exceeded);
  wire.front() = std::byte{ 255 };
  reject(packing::decode_for(wire, 2, storage), errc::numeric_overflow);
  wire.front() = std::byte{};
  for (auto field : { 0, 3, 6 }) {
    wire.back() = static_cast<std::byte>(field);
    reject(packing::decode_for(wire, 2, storage), errc::invalid_payload);
  }
  wire.at(8) = std::byte{ 65 };
  reject(packing::decode_for(wire, 2, storage), errc::invalid_payload);
  words restored(2);
  auto const invalid = packing::decode_for(wire, 2, restored);
  REQUIRE(invalid.error_if());
  CHECK(*invalid.error_if() == dacoexec::failure{ errc::invalid_payload, dacoexec::field::code_length, 64 });
  reject(packing::decode_for(wire, 0, storage), errc::invalid_payload);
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
    auto const next = dacoexec::detail::packing::next_group(remaining);
    REQUIRE(next.value_if());
    CHECK(*next.value_if() == expected);
    CHECK(remaining.empty());
    auto const wire = reference_pack({ expected }, 64);
    bytes buffer(wire.size());
    auto const written = packing::encode_simple8b(values, buffer);
    REQUIRE(written.value_if());
    CHECK(*written.value_if() == wire.size());
    CHECK(buffer == wire);
    reject(packing::encode_simple8b(values, std::span(buffer).subspan(1)), errc::capacity_exceeded);
    CHECK(make_encode_simple8b(values) == wire);
    words restored(count);
    REQUIRE(packing::decode_simple8b(wire, count, restored).has_value());
    CHECK(restored == values);
    CHECK(read_decode_simple8b(wire, count) == values);
  }
  words mixed(360, 1);
  mixed.push_back(2);
  auto const wire = reference_pack({ 0, std::uint64_t{ 1 } << 60U, (std::uint64_t{ 15 } << 60U) + 2 }, 64);
  CHECK(make_encode_simple8b(mixed) == wire);
  CHECK(read_decode_simple8b(wire, mixed.size()) == mixed);
}

TEST_CASE("Simple-8b checks counts, implicit runs, field range and unused bits", "[packing]")
{
  words storage(241);
  CHECK(make_encode_simple8b({}).empty());
  CHECK(read_decode_simple8b({}, 0, { 0, 0 }).empty());
  bytes invalid_buffer(16);
  reject(packing::encode_simple8b(words{ 0, std::uint64_t{ 1 } << 60U }, invalid_buffer), errc::invalid_argument);
  bytes wire(8);
  for (std::size_t cut = 0; cut < wire.size(); ++cut) {
    reject(packing::decode_simple8b(std::span(wire).first(cut), 240, storage), errc::truncated_input);
  }
  words small(239);
  auto const extra = packing::decode_simple8b(wire, 239, small);
  REQUIRE(extra.error_if());
  CHECK(*extra.error_if() == dacoexec::failure{ errc::invalid_payload, dacoexec::field::selector, 60 });
  reject(packing::decode_simple8b(wire, 239, storage), errc::invalid_payload);
  reject(packing::decode_simple8b(wire, 241, storage), errc::truncated_input);
  reject(packing::decode_simple8b(wire, 240, storage, { .max_input_bytes_ = 8, .max_words_ = 239 }),
    errc::output_limit_exceeded);
  reject(packing::decode_simple8b(wire, 240, storage, { .max_input_bytes_ = 7, .max_words_ = 240 }),
    errc::capacity_exceeded);
  CHECK(read_decode_simple8b(wire, 240, { 8, 240 }) == words(240, 1));
  wire.front() = std::byte{ 1 };
  reject(packing::decode_simple8b(wire, 240, storage), errc::invalid_payload);
  wire.back() = std::byte{ 0x10 };
  reject(packing::decode_simple8b(wire, 120, storage), errc::invalid_payload);
  wire.back() = std::byte{ 0x81 };
  reject(packing::decode_simple8b(wire, 8, storage), errc::invalid_payload);
  wire.back() = std::byte{ 0x91 };
  reject(packing::decode_simple8b(wire, 7, storage), errc::invalid_payload);
}

TEST_CASE("Packed integer profiles accept varied data at exact and relaxed limits", "[packing]")
{
  words storage(241);
  words values(256);
  for (std::size_t i = 0; i < values.size(); ++i) { values.at(i) = i; }
  values.insert(values.end(), 240, 1);
  for (auto letter : std::string_view("abababab packed integer text")) {
    values.push_back(static_cast<unsigned char>(letter));
  }
  auto const fixed = make_pack(values, 8);
  auto const frames = make_encode_for(values);
  auto const simple = make_encode_simple8b(values);
  CHECK(fixed == reference_pack(values, 8));
  for (auto slack : { 0U, 1U }) {
    auto const cap = values.size() + slack;
    CHECK(read_unpack(fixed, 8, values.size(), { fixed.size() + slack, cap }) == values);
    CHECK(read_decode_for(frames, values.size(), { frames.size() + slack, cap }) == values);
    CHECK(read_decode_simple8b(simple, values.size(), { simple.size() + slack, cap }) == values);
  }
  reject(packing::unpack(
           fixed, 8, values.size(), storage, { .max_input_bytes_ = fixed.size(), .max_words_ = values.size() - 1 }),
    errc::output_limit_exceeded);
  reject(packing::decode_for(
           frames, values.size(), storage, { .max_input_bytes_ = frames.size(), .max_words_ = values.size() - 1 }),
    errc::output_limit_exceeded);
  reject(packing::decode_simple8b(
           simple, values.size(), storage, { .max_input_bytes_ = simple.size(), .max_words_ = values.size() - 1 }),
    errc::output_limit_exceeded);
}

// NOLINTEND(readability-magic-numbers,cppcoreguidelines-avoid-magic-numbers)
