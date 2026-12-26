#include "error_test_utils.hpp"
#include <dacoexec/bit.hpp>
#include <dacoexec/detail/bit/input.hpp>
#include <dacoexec/detail/bit/output.hpp>
#include <dacoexec/detail/integer_coding/common.hpp>
#include <dacoexec/detail/integer_coding/delta.hpp>
#include <dacoexec/detail/integer_coding/gamma.hpp>
#include <dacoexec/detail/integer_coding/golomb.hpp>
#include <dacoexec/detail/integer_coding/read.hpp>
#include <dacoexec/detail/integer_coding/rice.hpp>
#include <dacoexec/detail/integer_coding/write.hpp>
#include <dacoexec/detail/views/bits.hpp>
#include <dacoexec/detail/views/integer_encode.hpp>
#include <dacoexec/error.hpp>
#include <dacoexec/integer.hpp>
#include <dacoexec/result.hpp>
#include <dacoexec/views.hpp>
#include <string_view>

#include <catch2/catch_test_macros.hpp>

#include <array>
#include <concepts>
#include <cstddef>
#include <cstdint>
#include <iterator>
#include <limits>
#include <ranges>
#include <sstream>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace {

template<std::ranges::input_range R> auto collect(R &&range) -> std::vector<std::ranges::range_value_t<R>>
{
  std::vector<std::ranges::range_value_t<R>> result;
  for (auto const value : std::forward<R>(range)) { result.push_back(value); }
  return result;
}

template<std::ranges::input_range R> auto bit_string(R &&range) -> std::string
{
  std::string result;
  for (bool const bit : std::forward<R>(range)) { result.push_back(bit ? '1' : '0'); }
  return result;
}

namespace dv = dacoexec::detail::views;
namespace pv = dacoexec::views;
constexpr std::uint32_t golomb_divisor = 5;
constexpr unsigned rice_shift = 2;
constexpr auto maximum_integer = std::numeric_limits<std::uint64_t>::max();

using encode_range = decltype(std::declval<std::vector<std::uint64_t> &>() | dv::encode::gamma());
static_assert(std::ranges::input_range<encode_range>);
static_assert(!std::ranges::forward_range<encode_range>);
static_assert(!std::copyable<encode_range>);
static_assert(std::same_as<std::ranges::range_value_t<encode_range>, bool>);

template<typename R, typename Adaptor>
concept mapping_input = requires(R &&range, Adaptor adaptor) { std::forward<R>(range) | adaptor; };

using zigzag_encoder = decltype(pv::encode::zigzag());
using zigzag_decoder = decltype(pv::decode::zigzag());
using positive_encoder = decltype(pv::encode::positive());
static_assert(mapping_input<std::vector<int> &, zigzag_encoder>);
static_assert(mapping_input<std::vector<std::uint64_t> &, zigzag_decoder>);
static_assert(mapping_input<std::vector<unsigned> &, positive_encoder>);
static_assert(!mapping_input<std::vector<unsigned> &, zigzag_encoder>);
static_assert(!mapping_input<std::vector<int> &, zigzag_decoder>);
static_assert(!mapping_input<std::vector<int> &, positive_encoder>);
static_assert(!mapping_input<std::vector<bool> &, positive_encoder>);
static_assert(!mapping_input<std::vector<bool> &, zigzag_decoder>);
static_assert(!mapping_input<std::vector<double> &, zigzag_encoder>);

constexpr std::array signed_mapping_values{ 0, -1, 1, -2, 2 };
constexpr auto mapped_values = signed_mapping_values | pv::encode::zigzag();
static_assert(mapped_values[1] == 1U && mapped_values[3] == 3U);
static_assert(std::same_as<std::ranges::range_value_t<decltype(mapped_values)>, std::uint64_t>);
static_assert(std::same_as<std::ranges::range_value_t<decltype(mapped_values | pv::decode::zigzag())>, std::int64_t>);

}// namespace

TEST_CASE("public integer mappings preserve values and signed boundaries", "[integer_coding][views]")
{
  REQUIRE(collect(signed_mapping_values | pv::encode::zigzag()) == std::vector<std::uint64_t>{ 0, 1, 2, 3, 4 });
  constexpr auto minimum = std::numeric_limits<std::int64_t>::min();
  constexpr auto maximum = std::numeric_limits<std::int64_t>::max();
  std::vector<std::int64_t> const values{ minimum, maximum, -1, 0, 1 };
  auto mapped = pv::encode::zigzag()(values);
  REQUIRE(*mapped.begin() == maximum_integer);
  REQUIRE(collect(pv::decode::zigzag()(mapped)) == values);
  REQUIRE(collect(std::vector<int>{ -1, 0, 1 } | pv::encode::zigzag()) == std::vector<std::uint64_t>{ 1, 0, 2 });
  std::vector<std::uint64_t> const nonnegative{ 0, 1, maximum_integer - 1U };
  REQUIRE(collect(pv::encode::positive()(nonnegative)) == std::vector<std::uint64_t>{ 1, 2, maximum_integer });
  for (auto value : nonnegative) {
    auto const restored = dacoexec::integer::from_positive(value + 1);
    REQUIRE(restored.value_if());
    CHECK(*restored.value_if() == value);
  }
}

TEST_CASE("ZigZag accepts a move-only single pass source and maps lazily", "[integer_coding][views]")
{
  std::istringstream input("-2 1 0");
  auto mapped = std::ranges::istream_view<int>(input) | pv::encode::zigzag();
  CHECK(input.tellg() == 0);
  CHECK(collect(mapped) == std::vector<std::uint64_t>{ 3, 2, 0 });
}

TEST_CASE("integer encoder views emit exact codewords", "[integer_coding][views]")
{
  std::vector<std::uint64_t> const positive{ 1, 2, 3, 4, 13 };
  REQUIRE(bit_string(positive | dv::encode::gamma()) == "1010011001000001101");
  REQUIRE(bit_string(positive | dv::encode::delta()) == "1010001010110000100101");
  std::vector<std::uint64_t> const nonnegative{ 0, 1, 4, 5 };
  REQUIRE(bit_string(nonnegative | dv::encode::golomb(golomb_divisor)) == "00000101111000");
  REQUIRE(bit_string(nonnegative | dv::encode::rice(rice_shift)) == "00000110001001");
}

namespace {
namespace ic = dacoexec::detail::integer_coding::checked;

auto check_integer_prefix(std::string_view wire, std::uint64_t expected, auto decode) -> void
{
  constexpr std::size_t bits = 8;
  std::vector<std::byte> bytes((wire.size() + bits - 1) / bits);
  for (std::size_t i = 0; i < wire.size(); ++i) {
    if (wire.at(i) == '1') { bytes.at(i / bits) |= std::byte{ 1 } << (bits - 1 - i % bits); }
  }
  dacoexec::detail::bit::input reader;
  for (std::size_t cut = 0; cut < wire.size(); ++cut) {
    REQUIRE(reader.reset(bytes, cut).has_value());
    auto const missing = decode(reader);
    REQUIRE(missing.error_if());
    CHECK(*missing.error_if() == dacoexec::failure{ dacoexec::errc::truncated_input, dacoexec::field::input, cut });
  }
  REQUIRE(reader.reset(bytes, wire.size()).has_value());
  auto const actual = decode(reader);
  REQUIRE(actual.value_if());
  CHECK(*actual.value_if() == expected);
  CHECK(reader.remaining_bits() == 0);
}
}// namespace

TEST_CASE("Checked Gamma fields honor each bit boundary", "[integer]")
{
  check_integer_prefix("0001101", 13, [](auto &reader) { return ic::read_gamma(reader); });
}

TEST_CASE("Checked Delta fields honor each bit boundary", "[integer]")
{
  check_integer_prefix("00100101", 13, [](auto &reader) { return ic::read_delta(reader); });
}

TEST_CASE("Checked Rice fields honor each bit boundary", "[integer]")
{
  check_integer_prefix("111001", 13, [](auto &reader) { return ic::read_rice(reader, 2, { 3 }); });
  dacoexec::detail::bit::input reader;
  std::array<std::byte, 1> wire{ std::byte{ 0xe4 } };
  REQUIRE(reader.reset(wire, 6).has_value());
  auto const capped = ic::read_rice(reader, 2, { 2 });
  REQUIRE(capped.error_if());
  CHECK(
    *capped.error_if() == dacoexec::failure{ dacoexec::errc::codeword_limit_exceeded, dacoexec::field::integer, 2 });
}

TEST_CASE("Checked Golomb fields honor each bit boundary", "[integer]")
{
  check_integer_prefix("110110", 13, [](auto &reader) { return ic::read_golomb(reader, 5, { 2 }); });
}

TEST_CASE("Checked Exp-Golomb fields honor each bit boundary", "[integer]")
{
  check_integer_prefix("0010001", 13, [](auto &reader) { return ic::read_exp_golomb(reader, 2); });
}

TEST_CASE("Checked Fibonacci fields honor each bit boundary", "[integer]")
{
  check_integer_prefix("0000011", 13, [](auto &reader) { return ic::read_fibonacci(reader); });
}

TEST_CASE("Checked Omega fields honor each bit boundary", "[integer]")
{
  check_integer_prefix("1111010", 13, [](auto &reader) { return ic::read_omega(reader); });
}

TEST_CASE("Checked ULEB128 fields honor each bit boundary", "[integer]")
{
  check_integer_prefix("111001011000111000100110", 624485, [](auto &reader) { return ic::read_leb128<false>(reader); });
}

TEST_CASE("Checked SLEB128 fields honor each bit boundary", "[integer]")
{
  check_integer_prefix("01111111", UINT64_MAX, [](auto &reader) { return ic::read_leb128<true>(reader); });
}

TEST_CASE("Checked sequences preflight storage and preserve complete values", "[integer]")
{
  dacoexec::detail::bit::input reader;
  constexpr std::array wire{ std::byte{ 0xa6 } };
  REQUIRE(reader.reset(wire, 7).has_value());
  std::array<std::uint64_t, 4> output{};
  CHECK_FALSE(ic::read_gamma_sequence(reader, 5, output).has_value());
  CHECK(reader.bit_offset() == 0);
  auto const missing = ic::read_gamma_sequence(reader, 4, output);
  REQUIRE(missing.error_if());
  CHECK(*missing.error_if() == dacoexec::failure{ dacoexec::errc::truncated_input, dacoexec::field::input, 7 });
  CHECK(output == std::array<std::uint64_t, 4>{ 1, 2, 3, 0 });
}

TEST_CASE("Checked positive decoding covers both boundaries", "[integer]")
{
  auto const bad = ic::from_positive(0);
  REQUIRE(bad.error_if());
  CHECK(*bad.error_if() == dacoexec::failure{ dacoexec::errc::invalid_argument, dacoexec::field::input });
  auto const good = ic::from_positive(UINT64_MAX);
  REQUIRE(good.value_if());
  CHECK(*good.value_if() == UINT64_MAX - 1);
}

namespace {
auto check_integer_encoding(std::string_view expected, auto encode) -> void
{
  constexpr std::size_t bits = 8;
  std::vector<std::byte> bytes((expected.size() + bits - 1) / bits);
  dacoexec::detail::bit::bounded_output writer(bytes);
  REQUIRE(encode(writer).has_value());
  auto const done = writer.finish();
  REQUIRE(done.value_if());
  CHECK(*done.value_if() == bytes.size() * bits - expected.size());
  for (std::size_t i = 0; i < expected.size(); ++i) {
    CHECK(((bytes.at(i / bits) >> (bits - 1 - i % bits)) & std::byte{ 1 })
          == (expected.at(i) == '1' ? std::byte{ 1 } : std::byte{}));
  }
  dacoexec::detail::bit::bounded_output small(std::span{ bytes }.subspan(1));
  auto const status = encode(small);
  if (status.has_value()) {
    auto const flush = small.finish();
    REQUIRE(flush.error_if());
    CHECK(flush.error_if()->code_ == dacoexec::errc::capacity_exceeded);
  } else {
    CHECK(status.error_if()->code_ == dacoexec::errc::capacity_exceeded);
  }
}
}// namespace

TEST_CASE("Checked Gamma emission matches exact bits and stops at capacity", "[integer]")
{
  check_integer_encoding("0001101", [](auto &writer) { return ic::write_gamma(writer, 13); });
}

TEST_CASE("Checked Delta emission matches exact bits and stops at capacity", "[integer]")
{
  check_integer_encoding("00100101", [](auto &writer) { return ic::write_delta(writer, 13); });
}

TEST_CASE("Checked Rice emission matches exact bits and stops at capacity", "[integer]")
{
  check_integer_encoding("111001", [](auto &writer) { return ic::write_rice(writer, 13, 2); });
  dacoexec::detail::bit::bounded_output writer({});
  auto const full = ic::write_rice(writer, UINT64_MAX, 0);
  REQUIRE(full.error_if());
  CHECK(full.error_if()->code_ == dacoexec::errc::capacity_exceeded);
}

TEST_CASE("Checked Golomb emission matches exact bits and stops at capacity", "[integer]")
{
  check_integer_encoding("110110", [](auto &writer) { return ic::write_golomb(writer, 13, 5); });
}

TEST_CASE("Checked Exp-Golomb emission matches exact bits and stops at capacity", "[integer]")
{
  check_integer_encoding("0010001", [](auto &writer) { return ic::write_exp_golomb(writer, 13, 2); });
}

TEST_CASE("Checked Fibonacci emission matches exact bits and stops at capacity", "[integer]")
{
  check_integer_encoding("0000011", [](auto &writer) { return ic::write_fibonacci(writer, 13); });
}

TEST_CASE("Checked Omega emission matches exact bits and stops at capacity", "[integer]")
{
  check_integer_encoding("1111010", [](auto &writer) { return ic::write_omega(writer, 13); });
}

TEST_CASE("Checked ULEB128 emission matches exact bits and stops at capacity", "[integer]")
{
  check_integer_encoding(
    "111001011000111000100110", [](auto &writer) { return ic::write_leb128<false>(writer, 624485); });
}

TEST_CASE("Checked SLEB128 emission matches exact bits and stops at capacity", "[integer]")
{
  check_integer_encoding("01111111", [](auto &writer) { return ic::write_leb128<true>(writer, UINT64_MAX); });
}

TEST_CASE("Checked positive offset cannot wrap", "[integer]")
{
  auto const bad = ic::to_positive(UINT64_MAX);
  REQUIRE(bad.error_if());
  CHECK(bad.error_if()->code_ == dacoexec::errc::numeric_overflow);
  auto const first = ic::to_positive(0);
  REQUIRE(first.value_if());
  CHECK(*first.value_if() == 1);
}

TEST_CASE("Checked sequence output stops reading after a failed element", "[integer]")
{
  std::istringstream input("1 0 3");
  dacoexec::detail::bit::bounded_output writer({});
  auto const failed = ic::write_gamma_sequence(writer, std::ranges::istream_view<std::uint64_t>(input));
  REQUIRE(failed.error_if());
  CHECK(failed.error_if()->code_ == dacoexec::errc::invalid_argument);
  unsigned next = 0;
  input >> next;
  CHECK(next == 3);
}
