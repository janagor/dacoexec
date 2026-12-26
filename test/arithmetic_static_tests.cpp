#include "support/range_cases.hpp"
#include <catch2/catch_test_macros.hpp>
#include <dacoexec/detail/arithmetic/binary/probabilities.hpp>
#include <dacoexec/detail/model/entropy_output.hpp>
#include <dacoexec/detail/model/entropy_table.hpp>

#include <array>
#include <initializer_list>
#include <iterator>
#include <limits>
#include <random>
#include <ranges>
#include <sstream>
#include <vector>

// NOLINTBEGIN(cppcoreguidelines-avoid-magic-numbers,readability-magic-numbers)
namespace {
namespace ranges_test = dacoexec::test::intervals;
namespace arithmetic = dacoexec::detail::arithmetic;
namespace model = dacoexec::detail::model;

struct noncopyable_byte
{
  std::byte value_;

  explicit noncopyable_byte(std::byte value) : value_(value) {}

  noncopyable_byte(noncopyable_byte const &) = delete;
  auto operator=(noncopyable_byte const &) -> noncopyable_byte & = delete;

  operator std::byte() const { return value_; }
};

struct proxy_range
{
  struct iterator
  {
    using value_type = std::byte;
    using difference_type = std::ptrdiff_t;
    using iterator_concept = std::input_iterator_tag;
    noncopyable_byte *position_ = nullptr;

    auto operator*() const -> noncopyable_byte & { return *position_; }

    auto operator++() -> iterator &
    {
      ++position_;
      return *this;
    }

    void operator++(int) { ++*this; }

    auto operator==(iterator const &) const -> bool = default;
  };

  std::span<noncopyable_byte> values_;

  auto begin() const -> iterator { return { values_.data() }; }

  auto end() const -> iterator { return { values_.data() + values_.size() }; }
};

static_assert(dacoexec::detail::byte_input_range<proxy_range>);
static_assert(!std::ranges::forward_range<proxy_range>);
static_assert(!std::copy_constructible<noncopyable_byte>);

auto bytes(std::initializer_list<unsigned> values) -> std::vector<std::byte>
{
  std::vector<std::byte> result;
  for (auto value : values) { result.push_back(static_cast<std::byte>(value)); }
  return result;
}

void check_round_trip(std::vector<std::byte> const &input, unsigned precision = 12)
{
  auto const probabilities = ranges_test::fixed(input, precision);
  auto const metadata = ranges_test::metadata(probabilities);
  auto const restored = ranges_test::restore(metadata);
  REQUIRE(restored.frequencies_ == probabilities.frequencies_);
  REQUIRE(restored.cumulative_ == probabilities.cumulative_);
  auto const payload = ranges_test::pack(input, probabilities);
  REQUIRE(ranges_test::pack(input, probabilities) == payload);
  REQUIRE(ranges_test::decoded(payload, input.size(), restored) == input);
}
}// namespace

TEST_CASE("Static range model reuses shared normalization", "[arithmetic][model]")
{
  auto const input = bytes({ 'A', 'B', 'A', 'A', 'C', 'B' });
  auto const probabilities = ranges_test::fixed(input);
  REQUIRE(probabilities.precision_ == 12);
  REQUIRE(probabilities.total() == 4096);

  REQUIRE(probabilities.frequencies_.at('A') == 2048);
  REQUIRE(probabilities.frequencies_.at('B') == 1365);
  REQUIRE(probabilities.frequencies_.at('C') == 683);
  std::uint32_t sum = 0;
  for (std::size_t symbol = 0; symbol < model::alphabet_size; ++symbol) {
    auto const frequency = probabilities.frequencies_.at(symbol);
    REQUIRE(probabilities.cumulative_.at(symbol) == sum);
    for (std::uint32_t offset = 0; offset < frequency; ++offset) {
      REQUIRE(probabilities.symbol_at(sum + offset) == symbol);
    }
    sum += frequency;
  }
  REQUIRE(sum == 4096);
}

TEST_CASE("Static range blocks cover sparse skewed and full byte alphabets", "[arithmetic][model]")
{
  check_round_trip(bytes({ 0 }));
  check_round_trip(std::vector<std::byte>(100000, std::byte{ 255 }));
  std::vector<std::byte> all;
  for (unsigned index = 0; index < 65536; ++index) { all.push_back(static_cast<std::byte>(index % 256)); }
  check_round_trip(all);
  std::mt19937 random(42);
  for (unsigned alphabet : { 2U, 17U, 256U }) {
    std::vector<std::byte> input(20000);
    for (auto &value : input) { value = static_cast<std::byte>(random() % alphabet); }
    for (unsigned precision : { 8U, 12U, 16U }) { check_round_trip(input, precision); }
  }
  std::vector<std::byte> skewed(100000, std::byte{ 0 });
  for (unsigned symbol = 1; symbol < 256; ++symbol) { skewed.push_back(static_cast<std::byte>(symbol)); }
  auto const probabilities = ranges_test::fixed(skewed);
  for (auto frequency : probabilities.frequencies_) { REQUIRE(frequency > 0); }
  check_round_trip(skewed);
}

TEST_CASE("Static range adapter accepts single pass and signed byte sources", "[arithmetic][model]")
{
  std::vector<signed char> const input{ 0, -128, -1, 127, -128 };
  auto const probabilities = ranges_test::fixed(input);
  auto const payload = ranges_test::pack(input, probabilities);
  REQUIRE(ranges_test::decoded(payload, input.size(), probabilities) == bytes({ 0, 128, 255, 127, 128 }));
  std::istringstream counting("ABAACBBB");
  std::istringstream encoding("ABAACBBB");
  auto const single_pass = ranges_test::fixed(std::ranges::istream_view<char>(counting));
  auto const encoded = ranges_test::pack(std::ranges::istream_view<char>(encoding), single_pass);
  REQUIRE(ranges_test::decoded(encoded, 8, single_pass) == bytes({ 'A', 'B', 'A', 'A', 'C', 'B', 'B', 'B' }));
}

TEST_CASE("Static range metadata has deterministic sparse representation", "[arithmetic][model]")
{
  auto const probabilities = ranges_test::fixed(bytes({ 0, 255 }));
  auto const golden = bytes({ 12, 2, 0, 0, 255, 7, 255, 255, 7 });
  REQUIRE(ranges_test::metadata(probabilities) == golden);
  REQUIRE(ranges_test::metadata(ranges_test::restore(golden)) == golden);
  auto const single = ranges_test::fixed(bytes({ 255 }), 16);
  REQUIRE(ranges_test::metadata(single) == bytes({ 16, 1, 0, 255, 255, 255 }));
  REQUIRE(ranges_test::restore(ranges_test::metadata(single)).frequencies_ == single.frequencies_);
}

TEST_CASE("Static range encoding accepts noncopyable lvalue proxies", "[arithmetic][model]")
{
  std::array values{ noncopyable_byte{ std::byte{ 0 } },
    noncopyable_byte{ std::byte{ 128 } },
    noncopyable_byte{ std::byte{ 255 } },
    noncopyable_byte{ std::byte{ 128 } } };
  proxy_range source{ values };
  auto const probabilities = ranges_test::fixed(source);
  auto const payload = ranges_test::pack(source, probabilities);
  REQUIRE(ranges_test::decoded(payload, values.size(), probabilities) == bytes({ 0, 128, 255, 128 }));
}

TEST_CASE("Static range models round trip at every supported precision", "[arithmetic][model]")
{
  for (unsigned precision = 1; precision <= 16; ++precision) {
    CAPTURE(precision);
    check_round_trip(bytes({ 0, 255, 0, 0, 255, 0 }), precision);
    if (precision >= 2) { check_round_trip(bytes({ 0, 128, 255, 127, 255, 128, 0 }), precision); }
    auto const alphabet = std::min(256U, 1U << precision);
    std::vector<std::byte> input;
    for (unsigned symbol = 0; symbol < alphabet; ++symbol) { input.push_back(static_cast<std::byte>(symbol)); }
    // Both dense and sparse models exercise all slots, including long gaps.
    for (auto const &symbols : { input, bytes({ 0, 128, 255 }) }) {
      if (precision == 1 && symbols.size() > alphabet) { continue; }
      auto const probabilities = ranges_test::fixed(symbols, precision);
      auto const lookup = ranges_test::lookup(probabilities);
      REQUIRE(lookup.size() == (1U << precision));
      for (std::uint32_t slot = 0; slot < probabilities.total(); ++slot) {
        REQUIRE(lookup.at(slot) == probabilities.symbol_at(slot));
      }
    }
  }
}

TEST_CASE("Static range block integration preserves golden bytes", "[arithmetic][model]")
{
  auto const input = bytes({ 0, 255, 255, 0, 255, 0, 0, 255 });
  auto const probabilities = ranges_test::fixed(input, 1);
  auto const golden = bytes({ 0, 0x68, 0xff, 0xff, 0xfc, 0 });
  REQUIRE(ranges_test::metadata(probabilities) == bytes({ 1, 2, 0, 0, 0, 0, 255, 0, 0 }));
  REQUIRE(ranges_test::pack(input, probabilities) == golden);
  REQUIRE(ranges_test::decoded(golden, input.size(), probabilities) == input);
}

TEST_CASE("Static range model rejects malformed metadata and invalid sources", "[arithmetic][model]")
{
  model::entropy_table parsed;
  auto const valid = bytes({ 12, 2, 0, 0, 255, 7, 255, 255, 7 });
  for (std::size_t size = 0; size < valid.size(); ++size) {
    REQUIRE(parsed.parse(std::span(valid).first(size), 0).error_if()->code_ == dacoexec::errc::invalid_frame);
  }
  for (auto const &bad : { bytes({ 0, 1, 0, 0, 0, 0 }),
         bytes({ 17, 1, 0, 0, 0, 0 }),
         bytes({ 12, 0, 0 }),
         bytes({ 12, 1, 1 }),
         bytes({ 12, 1, 0, 0, 0, 16 }),
         bytes({ 12, 1, 0, 0, 0, 0 }),
         bytes({ 12, 2, 0, 0, 255, 7, 0, 255, 7 }),
         bytes({ 12, 2, 0, 255, 255, 7, 0, 255, 7 }),
         bytes({ 12, 1, 0, 0, 255, 15, 0 }) }) {
    REQUIRE(parsed.parse(bad, 0).error_if()->code_ == dacoexec::errc::invalid_frame);
  }
  for (auto precision : { 0U, 17U }) {
    CHECK(
      model::normalized_table(bytes({ 1 }), parsed, precision).error_if()->code_ == dacoexec::errc::invalid_argument);
  }
  CHECK_FALSE(model::normalized_table(bytes({ 0, 1, 2 }), parsed, 1).has_value());
  auto const probabilities = ranges_test::fixed(bytes({ 0 }));
  arithmetic::range_writer writer;
  CHECK(writer.encode(0, probabilities.frequencies_.at(1), probabilities.total()).error_if()->code_
        == dacoexec::errc::invalid_argument);
}

TEST_CASE("Static range adapter checks exact payload termination", "[arithmetic][model]")
{
  auto const input = bytes({ 0, 255, 128, 0, 128, 255, 255 });
  auto const probabilities = ranges_test::fixed(input);
  auto const payload = ranges_test::pack(input, probabilities);
  std::vector<std::byte> output(input.size());
  for (std::size_t size = 0; size < payload.size(); ++size) {
    REQUIRE(ranges_test::unpack(std::span(payload).first(size), output, probabilities).error_if()->code_
            == dacoexec::errc::invalid_payload);
  }
  auto trailing = payload;
  trailing.push_back(std::byte{});
  CHECK(ranges_test::unpack(trailing, output, probabilities).error_if()->code_ == dacoexec::errc::invalid_payload);
  auto const empty = ranges_test::pack(std::vector<std::byte>{}, probabilities);
  REQUIRE(empty == bytes({ 0, 0, 0, 0, 0 }));
  REQUIRE(ranges_test::decoded(empty, 0, probabilities).empty());
}

TEST_CASE("DAC1 sparse model accepts every split and names the offending field", "[arithmetic][model]")
{
  using dacoexec::failure;
  using dacoexec::field;
  using dacoexec::errc;
  namespace codec = dacoexec::detail::codec;
  for (auto precision : { 1U, 8U, 12U, 16U }) {
    auto const original = ranges_test::fixed(std::array{ std::byte{ 1 }, std::byte{ 3 }, std::byte{ 3 } }, precision);
    auto const bytes = ranges_test::metadata(original);
    for (std::size_t split = 0; split <= bytes.size(); ++split) {
      model::metadata_reader reader;
      codec::session state{};
      state.final_bytes_ = bytes.size();
      codec::step_io pages{ state, std::span(bytes).first(split), {} };
      auto const first = reader.read(pages, model::model_layout::sparse, 0);
      REQUIRE(first.value_if());
      CHECK(*first.value_if() == (split == bytes.size()));
      pages.input_ = std::span(bytes).subspan(split);
      REQUIRE(*reader.read(pages, model::model_layout::sparse, 0).value_if());
      model::entropy_table table;
      REQUIRE(table.parse(reader.bytes(), 0).has_value());
      CHECK(table.frequencies_ == original.frequencies_);
      CHECK(table.cumulative_ == original.cumulative_);
      for (auto slot : { 0U, table.total() / 2, table.total() - 1 }) {
        CHECK(table.symbol_at(slot) == original.symbol_at(slot));
      }
    }
    for (std::size_t offset : { 0U, 1U, 4U, 6U }) {
      auto invalid = bytes;
      invalid.at(offset) = std::byte{};
      if (offset == 4) {
        invalid.at(4) = std::byte{ 255 };
        invalid.at(5) = std::byte{ 255 };
      }
      model::entropy_table table;
      auto const rejected = table.parse(invalid, 168);
      REQUIRE(rejected.error_if());
      CHECK(*rejected.error_if() == failure{ errc::invalid_frame, field::normalized_counts, 168 + 8 * offset });
    }
  }
}

TEST_CASE("DAC1 normalized metadata preserves model probabilities", "[arithmetic][model]")
{
  model::entropy_output output;
  model::entropy_table table;
  for (auto count : { 1U, 2U, 127U, 256U }) {
    std::vector<std::byte> source;
    for (unsigned symbol = 0; symbol < count; ++symbol) {
      source.insert(source.end(), 1 + symbol % 5, static_cast<std::byte>(symbol));
    }
    for (auto precision : { 8U, 12U, 16U }) {
      auto const expected = ranges_test::fixed(source, precision);
      REQUIRE(model::normalized_table(source, table, precision).has_value());
      CHECK(table.frequencies_ == expected.frequencies_);
      output.sparse(table);
      CHECK(std::ranges::equal(output.bytes(), ranges_test::metadata(expected)));
      auto const fixed = arithmetic::binary_probabilities(source, precision);
      REQUIRE(fixed.value_if());
      REQUIRE(arithmetic::binary_metadata(*fixed.value_if(), output).has_value());
      auto const zero = dacoexec::detail::support::read_u16_le(output.bytes().first<2>()) + 1U;
      auto const one = dacoexec::detail::support::read_u16_le(output.bytes().last<2>()) + 1U;
      CHECK(zero + one == (1U << precision));
      CHECK(zero == fixed.value_if()->zero_frequency_);
      CHECK(one == fixed.value_if()->one_frequency_);
    }
  }
  CHECK_FALSE(arithmetic::binary_probabilities({}, 0).has_value());
  CHECK_FALSE(arithmetic::binary_metadata({ 0, 1 }, output).has_value());
  CHECK_FALSE(model::normalized_table({}, table).has_value());
}

// NOLINTEND(cppcoreguidelines-avoid-magic-numbers,readability-magic-numbers)
