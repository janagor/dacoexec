#include "support/integer_assertions.hpp"
#include <dacoexec/bit.hpp>
#include <dacoexec/detail/integer_coding/domain.hpp>
#include <dacoexec/detail/integer_coding/write.hpp>
#include <dacoexec/detail/integer_coding/zigzag.hpp>
#include <dacoexec/detail/support/byte.hpp>
#include <dacoexec/errc.hpp>
#include <dacoexec/integer.hpp>
#include <span>

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <array>
#include <concepts>
#include <cstddef>
#include <cstdint>
#include <iterator>
#include <limits>
#include <memory>
#include <ranges>
#include <sstream>
#include <stdexcept>
#include <vector>

using dacoexec::test::valid_integer;
using dacoexec::test::reject_integer;

namespace {

constexpr auto signed_minimum = std::numeric_limits<std::int64_t>::min();
constexpr auto signed_maximum = std::numeric_limits<std::int64_t>::max();
constexpr auto unsigned_maximum = std::numeric_limits<std::uint64_t>::max();
constexpr auto byte_bits = dacoexec::detail::support::bits_per_byte;
constexpr auto rice_shift = 2U;
constexpr auto golomb_divisor = 5U;
constexpr auto sequence_repetitions = 64U;
constexpr std::array<std::uint64_t, 4> positive_values{ 1U, 2U, 3U, 13U };

struct single_pass_numbers
{
  std::unique_ptr<std::istringstream> stream_;

  [[nodiscard]] auto begin() const -> std::istream_iterator<std::uint64_t>
  { return std::istream_iterator<std::uint64_t>{ *stream_ }; }

  static auto end() -> std::istream_iterator<std::uint64_t> { return {}; }
};

struct member_begin
{
  std::array<unsigned, 3> words_{ 1, 2, 3 };

  [[nodiscard]] auto begin() const noexcept { return words_.begin(); }

  friend auto end(member_begin const &source) noexcept { return source.words_.end(); }
};

struct member_end
{
  std::array<unsigned, 3> words_{ 1, 2, 3 };

  friend auto begin(member_end const &source) noexcept { return source.words_.begin(); }

  [[nodiscard]] auto end() const noexcept { return words_.end(); }
};

static_assert(std::ranges::input_range<member_begin>);
static_assert(std::ranges::input_range<member_end>);

struct proxy_cursor
{
  using value_type = unsigned;
  using difference_type = std::ptrdiff_t;

  struct proxy
  {
    unsigned value_;

    // NOLINTNEXTLINE(google-explicit-constructor,hicpp-explicit-conversions) Single-pass proxy.
    operator unsigned() const && noexcept { return value_; }
  };

  unsigned current_ = 1;

  auto operator*() const -> proxy { return { current_ }; }

  auto operator++() -> proxy_cursor &
  {
    ++current_;
    return *this;
  }

  void operator++(int) { ++*this; }

  friend auto operator==(proxy_cursor const &cursor, [[maybe_unused]] std::default_sentinel_t sentinel) -> bool
  { return cursor.current_ == 4; }
};

static_assert(std::input_iterator<proxy_cursor>);
static_assert(!std::convertible_to<proxy_cursor::proxy &, unsigned>);

static_assert(dacoexec::detail::integer_coding::checked::unsigned_integer_range<single_pass_numbers>);
static_assert(!std::ranges::forward_range<single_pass_numbers>);
static_assert(!std::copy_constructible<single_pass_numbers>);
static_assert(!dacoexec::detail::integer_coding::checked::unsigned_integer_range<std::array<std::int64_t, 1>>);
static_assert(!dacoexec::detail::integer_coding::checked::unsigned_integer_range<std::array<bool, 1>>);
static_assert(dacoexec::detail::integer_coding::zigzag_encode(signed_minimum) == unsigned_maximum);
static_assert(dacoexec::detail::integer_coding::zigzag_decode(unsigned_maximum) == signed_minimum);
static_assert(
  dacoexec::detail::integer_coding::zigzag_decode(dacoexec::detail::integer_coding::zigzag_encode(signed_maximum))
  == signed_maximum);
static_assert(valid_integer(dacoexec::integer::to_positive(0U)) == 1U);
static_assert(valid_integer(dacoexec::integer::from_positive(unsigned_maximum)) == unsigned_maximum - 1U);

constexpr auto constexpr_sequence() -> bool
{
  constexpr auto gamma_bits = 7U;
  std::array<std::byte, 1> const bytes{ std::byte{ 0b10100110 } };
  std::array<std::uint64_t, 3> values{};
  dacoexec::bit_reader reader;
  return reader.reset(bytes, gamma_bits).has_value()
         && dacoexec::integer::read_gamma_sequence(reader, values.size(), values).has_value()
         && values == std::array<std::uint64_t, 3>{ 1U, 2U, 3U } && reader.remaining_bits() == 0U;
}

static_assert(constexpr_sequence());

}// namespace

TEST_CASE("integer coding sequence helpers concatenate codecs without finalizing", "[integer_coding][sequence]")
{
  std::vector<std::byte> bytes;
  dacoexec::bit_writer writer{ std::back_inserter(bytes) };
  for (unsigned index = 0; index < sequence_repetitions; ++index) {
    REQUIRE(dacoexec::integer::write_gamma_sequence(writer, positive_values).has_value());
    REQUIRE(dacoexec::integer::write_delta_sequence(writer, positive_values).has_value());
    REQUIRE(dacoexec::integer::write_golomb_sequence(writer, positive_values, golomb_divisor).has_value());
    REQUIRE(dacoexec::integer::write_rice_sequence(writer, positive_values, rice_shift).has_value());
  }
  auto const padding = valid_integer(writer.finish());
  dacoexec::bit_reader reader;
  REQUIRE(reader.reset(bytes, (bytes.size() * byte_bits) - padding).has_value());
  for (unsigned index = 0; index < sequence_repetitions; ++index) {
    std::array<std::uint64_t, positive_values.size()> decoded{};
    REQUIRE(dacoexec::integer::read_gamma_sequence(reader, decoded.size(), decoded).has_value());
    REQUIRE(decoded == positive_values);
    REQUIRE(dacoexec::integer::read_delta_sequence(reader, decoded.size(), decoded).has_value());
    REQUIRE(decoded == positive_values);
    REQUIRE(dacoexec::integer::read_golomb_sequence(reader, decoded.size(), decoded, golomb_divisor).has_value());
    REQUIRE(decoded == positive_values);
    REQUIRE(dacoexec::integer::read_rice_sequence(reader, decoded.size(), decoded, rice_shift).has_value());
    REQUIRE(decoded == positive_values);
  }
  REQUIRE(reader.remaining_bits() == 0U);
}

TEST_CASE("integer sequences accept mixed member and free endpoints", "[integer_coding][sequence]")
{
  auto const check = [](auto &source) -> void {
    std::array<std::byte, 1> bytes{};
    dacoexec::bit_writer writer{ std::span(bytes) };
    REQUIRE(dacoexec::integer::write_gamma_sequence(writer, source).has_value());
    CHECK(valid_integer(writer.finish()) == 1);
    CHECK(bytes.front() == std::byte{ 0b10100110 });
  };
  member_begin first;
  member_end second;
  check(first);
  check(second);
}

TEST_CASE("integer sequence writers convert temporary single-pass proxies", "[integer_coding][sequence]")
{
  std::array<std::byte, 1> bytes{};
  dacoexec::bit_writer writer{ std::span(bytes) };
  auto source = std::ranges::subrange(proxy_cursor{}, std::default_sentinel);
  REQUIRE(dacoexec::integer::write_gamma_sequence(writer, source).has_value());
  CHECK(valid_integer(writer.finish()) == 1);
  CHECK(bytes.front() == std::byte{ 0b10100110 });
}

TEST_CASE("integer coding sequences accept move-only single-pass sources", "[integer_coding][sequence]")
{
  single_pass_numbers const source{ std::make_unique<std::istringstream>("1 2 3 13") };
  std::vector<std::byte> bytes;
  dacoexec::bit_writer writer{ std::back_inserter(bytes) };
  REQUIRE(dacoexec::integer::write_gamma_sequence(writer, source).has_value());
  auto const padding = valid_integer(writer.finish());
  dacoexec::bit_reader reader;
  REQUIRE(reader.reset(bytes, (bytes.size() * byte_bits) - padding).has_value());
  std::vector<std::uint64_t> decoded;
  decoded.resize(positive_values.size());
  REQUIRE(dacoexec::integer::read_gamma_sequence(reader, positive_values.size(), decoded).has_value());
  REQUIRE(std::ranges::equal(decoded, positive_values));
}

TEST_CASE("signed mappings compose with integer coding sequences", "[integer_coding][sequence]")
{
  constexpr std::array<std::int64_t, 5> signed_values{ 0, -1, 1, -2, signed_maximum };
  for (auto const value : signed_values) {
    REQUIRE(
      dacoexec::detail::integer_coding::zigzag_decode(dacoexec::detail::integer_coding::zigzag_encode(value)) == value);
  }
  reject_integer(dacoexec::integer::to_positive(dacoexec::detail::integer_coding::zigzag_encode(signed_minimum)),
    dacoexec::errc::numeric_overflow);
  reject_integer(dacoexec::integer::from_positive(0U), dacoexec::errc::invalid_argument);

  auto mapped = signed_values | std::views::transform([](std::int64_t value) -> std::uint64_t {
    return valid_integer(dacoexec::integer::to_positive(dacoexec::detail::integer_coding::zigzag_encode(value)));
  });
  std::vector<std::byte> bytes;
  dacoexec::bit_writer writer{ std::back_inserter(bytes) };
  REQUIRE(dacoexec::integer::write_delta_sequence(writer, mapped).has_value());
  auto const padding = valid_integer(writer.finish());
  dacoexec::bit_reader reader;
  REQUIRE(reader.reset(bytes, (bytes.size() * byte_bits) - padding).has_value());
  std::vector<std::uint64_t> decoded;
  decoded.resize(signed_values.size());
  REQUIRE(dacoexec::integer::read_delta_sequence(reader, signed_values.size(), decoded).has_value());
  for (auto &value : decoded) { value = valid_integer(dacoexec::integer::from_positive(value)); }
  for (std::size_t index = 0; index < signed_values.size(); ++index) {
    REQUIRE(dacoexec::detail::integer_coding::zigzag_decode(decoded.at(index)) == signed_values.at(index));
  }
}

TEST_CASE("empty sequences and failures preserve explicit boundaries", "[integer_coding][sequence]")
{
  std::array<std::uint64_t, 0> const empty{};
  std::vector<std::byte> bytes;
  dacoexec::bit_writer writer{ std::back_inserter(bytes) };
  REQUIRE(dacoexec::integer::write_gamma_sequence(writer, empty).has_value());
  reject_integer(dacoexec::integer::write_rice_sequence(writer, empty, dacoexec::detail::integer_coding::integer_bits),
    dacoexec::errc::invalid_argument);
  reject_integer(dacoexec::integer::write_golomb_sequence(writer, empty, 0U), dacoexec::errc::invalid_argument);
  REQUIRE(dacoexec::integer::write_gamma_sequence(writer, positive_values).has_value());
  auto const padding = valid_integer(writer.finish());
  dacoexec::bit_reader reader;
  REQUIRE(reader.reset(bytes, (bytes.size() * byte_bits) - padding).has_value());
  std::vector<std::uint64_t> decoded;
  REQUIRE(dacoexec::integer::read_gamma_sequence(reader, 0, decoded).has_value());
  REQUIRE(decoded.empty());
  reject_integer(dacoexec::integer::read_golomb_sequence(reader, 0, decoded, 0), dacoexec::errc::invalid_argument);
  reject_integer(
    dacoexec::integer::read_rice_sequence(reader, 0, decoded, dacoexec::detail::integer_coding::integer_bits),
    dacoexec::errc::invalid_argument);
  REQUIRE(reader.remaining_bits() == (bytes.size() * byte_bits) - padding);
  decoded.resize(positive_values.size() + 1);
  reject_integer(
    dacoexec::integer::read_gamma_sequence(reader, decoded.size(), decoded), dacoexec::errc::truncated_input);
  CHECK(decoded.back() == 0);
  REQUIRE(std::ranges::equal(std::span(decoded).first(positive_values.size()), positive_values));
}

TEST_CASE("sequence callbacks and decoding limits propagate failures", "[integer_coding][sequence]")
{
  std::vector<std::byte> bytes;
  dacoexec::bit_writer writer{ std::back_inserter(bytes) };
  auto const fail_on_second = [](auto &out, std::uint64_t value) -> auto {
    if (value != positive_values.front()) { throw std::runtime_error("sequence encoder failure"); }
    return dacoexec::integer::write_gamma(out, value);
  };
  REQUIRE_THROWS_AS(dacoexec::detail::integer_coding::checked::write_sequence(writer, positive_values, fail_on_second),
    std::runtime_error);
  auto const padding = valid_integer(writer.finish());
  dacoexec::bit_reader reader;
  REQUIRE(reader.reset(bytes, (bytes.size() * byte_bits) - padding).has_value());
  std::vector<std::uint64_t> decoded;
  decoded.resize(1U);
  REQUIRE(dacoexec::integer::read_gamma_sequence(reader, 1U, decoded).has_value());
  REQUIRE(decoded == std::vector<std::uint64_t>{ positive_values.front() });
  REQUIRE(reader.remaining_bits() == 0U);

  bytes.clear();
  dacoexec::bit_writer rice_writer{ std::back_inserter(bytes) };
  constexpr std::array<std::uint64_t, 2> quotients{ 0U, 1U };
  REQUIRE(dacoexec::integer::write_rice_sequence(rice_writer, quotients, 0U).has_value());
  auto const rice_padding = valid_integer(rice_writer.finish());
  for (bool const golomb : std::array{ false, true }) {
    dacoexec::bit_reader bounded;
    REQUIRE(bounded.reset(bytes, (bytes.size() * byte_bits) - rice_padding).has_value());
    decoded.assign(quotients.size(), 1U);
    constexpr dacoexec::integer::decode_limits limits{ .max_unary_bits_ = 0 };
    auto const status = golomb ? dacoexec::integer::read_golomb_sequence(bounded, quotients.size(), decoded, 1, limits)
                               : dacoexec::integer::read_rice_sequence(bounded, quotients.size(), decoded, 0, limits);
    reject_integer(status, dacoexec::errc::codeword_limit_exceeded);
    REQUIRE(decoded == std::vector<std::uint64_t>{ 0, 1 });
  }
}
