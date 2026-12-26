#include "support/binary_cases.hpp"
#include <array>
#include <catch2/catch_test_macros.hpp>
#include <cstddef>
#include <cstdint>
#include <dacoexec/detail/arithmetic/binary/writer.hpp>
#include <initializer_list>
#include <iterator>
#include <limits>
#include <random>
#include <ranges>
#include <span>
#include <sstream>
#include <string>
#include <vector>

// Explicit probabilities, golden bytes, and malformed inputs.
// NOLINTBEGIN(cppcoreguidelines-avoid-magic-numbers,readability-magic-numbers)
namespace {
namespace arithmetic = dacoexec::detail::arithmetic;
using arithmetic::binary_model;

auto bytes(std::initializer_list<unsigned> values) -> std::vector<std::byte>
{
  std::vector<std::byte> result;
  for (auto value : values) { result.push_back(static_cast<std::byte>(value)); }
  return result;
}

auto encode(std::span<unsigned const> bits, binary_model probabilities) -> std::vector<std::byte>
{
  arithmetic::binary_writer encoder;
  for (auto bit : bits) { REQUIRE(encoder.encode(bit != 0, probabilities).has_value()); }
  return dacoexec::test::binary::collect(encoder);
}

void check(std::span<unsigned const> bits, binary_model probabilities, std::span<std::byte const> payload)
{
  dacoexec::test::binary::reader decoder{ payload };
  for (auto bit : bits) { REQUIRE(decoder.bit(probabilities) == (bit != 0)); }
  REQUIRE(decoder.finish().has_value());
}

auto consume(std::size_t bit_count, binary_model probabilities, std::span<std::byte const> payload)
  -> dacoexec::result<void>
{
  dacoexec::test::binary::reader decoder{ payload };
  for (std::size_t index = 0; index < bit_count; ++index) {
    auto const bit = decoder.next(probabilities);
    if (auto const *error = bit.error_if()) { return dacoexec::result<void>::fail(*error); }
  }
  return decoder.finish();
}
}// namespace

TEST_CASE("Binary arithmetic golden payloads", "[arithmetic][binary]")
{
  // Calculated independently using unbounded integer interval endpoints and
  // a textual bit stream. The skewed vectors exercise E3 as well as E1/E2.
  auto golden =
    [](std::vector<unsigned> const &bits, binary_model probabilities, std::vector<std::byte> const &expected) {
      REQUIRE(encode(bits, probabilities) == expected);
      REQUIRE(encode(bits, probabilities) == expected);
      check(bits, probabilities, expected);
    };
  golden({}, { 1, 1 }, bytes({ 0x40, 0, 0, 0 }));
  golden({ 0 }, { 1, 1 }, bytes({ 0x20, 0, 0, 0, 0 }));
  golden({ 1 }, { 1, 1 }, bytes({ 0xa0, 0, 0, 0, 0 }));
  golden({ 0, 1, 1, 0, 1, 0, 0, 1 }, { 1, 1 }, bytes({ 0x69, 0x40, 0, 0, 0 }));
  golden({ 1, 0, 1, 1, 0, 0, 1, 0, 1, 0, 0, 1 }, { 1, 2 }, bytes({ 0x76, 0x1c, 0, 0, 0, 0 }));
  std::vector<unsigned> alternating;
  for (unsigned index = 0; index < 40; ++index) { alternating.push_back(index % 2); }
  golden(alternating, { 3, 5 }, bytes({ 0x2f, 0x05, 0x39, 0x78, 0x29, 0xc0, 0, 0, 0 }));
  auto rare_zero = std::vector<std::byte>(40, std::byte{ 0 });
  rare_zero.insert(rare_zero.end(), { std::byte{ 0x40 }, std::byte{ 0 }, std::byte{ 0 }, std::byte{ 0 } });
  golden(std::vector<unsigned>(20, 0), { 1, 65535 }, rare_zero);
  auto rare_one = std::vector<std::byte>(40, std::byte{ 0xff });
  rare_one.insert(rare_one.end(), { std::byte{ 0x40 }, std::byte{ 0 }, std::byte{ 0 }, std::byte{ 0 } });
  golden(std::vector<unsigned>(20, 1), { 65535, 1 }, rare_one);
}

TEST_CASE("Binary arithmetic exhausts short sequences and probability extremes", "[arithmetic][binary]")
{
  std::array const models{ binary_model{ 1, 1 },
    binary_model{ 1, 2 },
    binary_model{ 3, 5 },
    binary_model{ 1, 65535 },
    binary_model{ 65535, 1 },
    binary_model{ 32768, 32768 } };
  for (auto probabilities : models) {
    for (unsigned length = 0; length <= 9; ++length) {
      for (unsigned pattern = 0; pattern < (1U << length); ++pattern) {
        std::vector<unsigned> bits;
        for (unsigned index = 0; index < length; ++index) { bits.push_back((pattern >> index) & 1U); }
        auto const payload = encode(bits, probabilities);
        check(bits, probabilities, payload);
      }
    }
  }
}

TEST_CASE("Binary arithmetic emits long pending runs and accepts changing models", "[arithmetic][binary]")
{
  // Each pair maps the full interval into its middle half, restoring the full
  // interval via E3 without emitting anything. The final E1/E2 flushes the run.
  for (bool flush_bit : { false, true }) {
    arithmetic::binary_writer encoder;
    for (unsigned index = 0; index < 4096; ++index) {
      REQUIRE(encoder.encode(true, { 1, 3 }).has_value());
      REQUIRE(encoder.encode(false, { 2, 1 }).has_value());
    }
    REQUIRE(encoder.encode(flush_bit, { 1, 1 }).has_value());
    auto const payload = dacoexec::test::binary::collect(encoder);
    REQUIRE(payload.front() == (flush_bit ? std::byte{ 0x80 } : std::byte{ 0x7f }));
    dacoexec::test::binary::reader decoder{ payload };
    for (unsigned index = 0; index < 4096; ++index) {
      REQUIRE(decoder.bit({ 1, 3 }));
      REQUIRE_FALSE(decoder.bit({ 2, 1 }));
    }
    REQUIRE(decoder.bit({ 1, 1 }) == flush_bit);
    REQUIRE(decoder.finish().has_value());
  }

  std::mt19937 random(182);
  std::vector<binary_model> models;
  std::vector<bool> bits;
  arithmetic::binary_writer encoder;
  for (unsigned index = 0; index < 20000; ++index) {
    auto const zero = 1U + static_cast<std::uint32_t>(random() % 65535);
    models.push_back({ zero, 65536 - zero });
    bits.push_back((random() & 1U) != 0);
    REQUIRE(encoder.encode(bits.back(), models.back()).has_value());
  }
  auto const payload = dacoexec::test::binary::collect(encoder);
  dacoexec::test::binary::reader decoder{ payload };
  for (std::size_t index = 0; index < bits.size(); ++index) {
    REQUIRE(decoder.bit(models.at(index)) == bits.at(index));
  }
  REQUIRE(decoder.finish().has_value());
}

TEST_CASE("Binary model counts bits and byte helpers preserve MSB-first order", "[arithmetic][binary]")
{
  auto const uniform = dacoexec::test::binary::fixed(std::vector<std::byte>{});
  REQUIRE(uniform.zero_frequency_ == 2048);
  REQUIRE(uniform.one_frequency_ == 2048);
  auto const zeros = dacoexec::test::binary::fixed(bytes({ 0 }));
  REQUIRE(zeros.zero_frequency_ == 3686);
  REQUIRE(zeros.one_frequency_ == 410);
  auto const ones = dacoexec::test::binary::fixed(bytes({ 255 }));
  REQUIRE(ones.zero_frequency_ == zeros.one_frequency_);
  REQUIRE(ones.one_frequency_ == zeros.zero_frequency_);
  std::vector<signed char> const signed_bytes{ -128, -1, 0 };
  auto const signed_model = dacoexec::test::binary::fixed(std::as_bytes(std::span(signed_bytes)));
  auto const byte_model = dacoexec::test::binary::fixed(bytes({ 128, 255, 0 }));
  REQUIRE(signed_model.zero_frequency_ == byte_model.zero_frequency_);
  REQUIRE(signed_model.one_frequency_ == byte_model.one_frequency_);
  for (unsigned precision : { 1U, 12U, 16U }) {
    auto const probabilities = dacoexec::test::binary::fixed(bytes({ 0, 0, 255 }), precision);
    REQUIRE(probabilities.total() == (1U << precision));
    REQUIRE(probabilities.zero_frequency_ >= probabilities.one_frequency_);
    REQUIRE(probabilities.one_frequency_ != 0);
  }

  REQUIRE(dacoexec::test::binary::pack(bytes({ 0x69 }), { 1, 1 }) == bytes({ 0x69, 0x40, 0, 0, 0 }));
  std::mt19937 random(63);
  std::vector<std::byte> input;
  for (unsigned index = 0; index < 20000; ++index) { input.push_back(static_cast<std::byte>(random() & 255U)); }
  for (unsigned index = 0; index < 256; ++index) { input.push_back(static_cast<std::byte>(index)); }
  auto const probabilities = dacoexec::test::binary::fixed(input);
  auto const payload = dacoexec::test::binary::pack(input, probabilities);
  std::vector<std::byte> restored(input.size());
  REQUIRE(dacoexec::test::binary::unpack(payload, restored, probabilities).has_value());
  REQUIRE(restored == input);
}

TEST_CASE("Binary arithmetic validates models and finalized use", "[arithmetic][binary]")
{
  auto const payload = bytes({ 0x40, 0, 0, 0 });
  arithmetic::binary_writer encoder;
  dacoexec::test::binary::reader decoder{ payload };
  for (auto probabilities : { binary_model{ 0, 1 },
         binary_model{ 1, 0 },
         binary_model{ 65536, 1 },
         binary_model{ 1, 65536 },
         binary_model{ std::numeric_limits<std::uint32_t>::max(), 1 } }) {
    REQUIRE(encoder.encode(false, probabilities).error_if()->code_ == dacoexec::errc::invalid_argument);
    REQUIRE(decoder.next(probabilities).error_if()->code_ == dacoexec::errc::invalid_argument);
  }
  for (auto precision : { 0U, 17U, std::numeric_limits<unsigned>::max() }) {
    REQUIRE(
      arithmetic::binary_probabilities(bytes({ 0 }), precision).error_if()->code_ == dacoexec::errc::invalid_argument);
  }
  REQUIRE(dacoexec::test::binary::collect(encoder) == payload);
  REQUIRE(decoder.finish().has_value());
  REQUIRE(decoder.finish().error_if()->code_ == dacoexec::errc::invalid_state);
  REQUIRE(decoder.next({}).error_if()->code_ == dacoexec::errc::invalid_state);
}

TEST_CASE("Binary arithmetic checks exact termination and rejects truncation", "[arithmetic][binary]")
{
  for (unsigned length = 0; length < 40; ++length) {
    std::vector<unsigned> bits;
    for (unsigned index = 0; index < length; ++index) { bits.push_back(index % 2); }
    auto const payload = encode(bits, { 3, 5 });
    for (std::size_t size = 0; size < payload.size(); ++size) {
      REQUIRE(consume(bits.size(), { 3, 5 }, std::span(payload).first(size)).error_if()->code_
              == dacoexec::errc::invalid_payload);
    }
    auto trailing = payload;
    trailing.push_back(std::byte{ 0 });
    REQUIRE(consume(bits.size(), { 3, 5 }, trailing).error_if()->code_ == dacoexec::errc::invalid_payload);
    auto bad_terminal = payload;
    bad_terminal.back() ^= std::byte{ 1 };
    REQUIRE(consume(bits.size(), { 3, 5 }, bad_terminal).error_if()->code_ == dacoexec::errc::invalid_payload);
  }
  auto const payload = encode(std::array{ 0U, 1U, 0U }, { 1, 1 });
  dacoexec::test::binary::reader early{ payload };
  REQUIRE(early.finish().error_if()->code_ == dacoexec::errc::invalid_payload);
  dacoexec::test::binary::reader late{ payload };
  for (unsigned index = 0; index < 4; ++index) { static_cast<void>(late.bit({ 1, 1 })); }
  REQUIRE(late.finish().error_if()->code_ == dacoexec::errc::invalid_payload);
}

TEST_CASE("DAC1 binary writer preserves E1 E2 E3 bytes up to the RAW threshold", "[arithmetic][binary]")
{
  std::mt19937 random{ 55 };
  std::vector<unsigned> bits;
  for (auto count : { 0U, 1U, 7U, 8U, 255U, 4096U }) {
    while (bits.size() < count) { bits.push_back(static_cast<unsigned>(random() & 1U)); }
    for (auto model :
      { binary_model{ 1, 1 }, binary_model{ 3, 5 }, binary_model{ 1, 65535 }, binary_model{ 65535, 1 } }) {
      auto const expected = encode(bits, model);
      for (auto limit :
        { std::size_t{ 0 }, std::size_t{ 1 }, expected.size() - 1, expected.size(), expected.size() + 1 }) {
        arithmetic::binary_writer writer({}, limit);
        for (auto bit : bits) {
          if (writer.full()) { break; }
          REQUIRE(writer.encode(bit != 0, model).has_value());
        }
        std::vector<std::byte> output;
        REQUIRE(writer.finish(output).has_value());
        REQUIRE(std::ranges::equal(output, std::span(expected).first(std::min(expected.size(), limit))));
        CHECK(writer.finish(output).error_if()->code_ == dacoexec::errc::invalid_state);
        CHECK(writer.encode(false, model).error_if()->code_ == dacoexec::errc::invalid_state);
      }
    }
  }
  arithmetic::binary_writer writer;
  CHECK(writer.encode(false, { 0, 1 }).error_if()->code_ == dacoexec::errc::invalid_argument);
}

// NOLINTEND(cppcoreguidelines-avoid-magic-numbers,readability-magic-numbers)
