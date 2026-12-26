#include "support/entropy_cases.hpp"
#include <catch2/catch_test_macros.hpp>
#include <dacoexec/detail/support/byte.hpp>

#include <array>
#include <cstddef>
#include <cstdint>
#include <limits>

TEST_CASE("Frequency normalization preserves support and handles full-width counts", "[model]")
{
  constexpr auto maximum = std::numeric_limits<std::uint64_t>::max();
  namespace model = dacoexec::detail::model;
  std::array<std::uint32_t, 2> pair{};
  REQUIRE(model::normalize_frequencies({ maximum - 1, 1 }, model::wire_precision, pair).has_value());
  REQUIRE(pair.front() == (1U << model::wire_precision) - 1);
  REQUIRE(pair.back() == 1);
  CHECK(model::normalize_frequencies({ maximum, 1 }, model::wire_precision, pair).error_if()->code_
        == dacoexec::errc::numeric_overflow);
  CHECK(model::normalize_frequencies({ 0, 0 }, model::wire_precision, pair).error_if()->code_
        == dacoexec::errc::invalid_argument);
  for (unsigned precision : { 0U, model::max_precision_bits + 1 }) {
    CHECK(
      model::normalize_frequencies({ 1, 1 }, precision, pair).error_if()->code_ == dacoexec::errc::invalid_argument);
  }
  model::frequency_table counts{};
  counts.fill(1);
  model::entropy_table table;
  REQUIRE(
    model::normalize_frequencies(counts, 1, table.frequencies_).error_if()->code_ == dacoexec::errc::invalid_argument);
  for (unsigned precision = dacoexec::detail::support::bits_per_byte;
    precision <= dacoexec::detail::model::max_precision_bits;
    ++precision) {
    auto const normalized = dacoexec::test::entropy::from_counts(counts, precision);
    std::uint32_t sum = 0;
    for (std::size_t symbol = 0; symbol < counts.size(); ++symbol) {
      REQUIRE(normalized.cumulative_.at(symbol) == sum);
      REQUIRE(normalized.frequencies_.at(symbol) > 0);
      sum += normalized.frequencies_.at(symbol);
    }
    REQUIRE(sum == normalized.total());
    REQUIRE(dacoexec::test::entropy::from_counts(counts, precision).frequencies_ == normalized.frequencies_);
  }
}

TEST_CASE("Frequency models reject inconsistent totals", "[model]")
{
  dacoexec::detail::model::entropy_table table;
  // Precision one requires a total of two, this model supplies only one.
  std::array<std::byte, 6> const metadata{ std::byte{ 1 }, std::byte{ 1 } };
  auto const status = table.parse(metadata, 0);
  REQUIRE(status.error_if());
  CHECK(status.error_if()->code_ == dacoexec::errc::invalid_frame);
  CHECK(status.error_if()->field_ == dacoexec::field::normalized_counts);
}
