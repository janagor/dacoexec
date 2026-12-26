#include <algorithm>
#include <array>
#include <bit>
#include <catch2/catch_message.hpp>
#include <catch2/catch_test_macros.hpp>
#include <cstddef>
#include <cstdint>
#include <dacoexec/detail/numeric/shuffle.hpp>
#include <dacoexec/errc.hpp>
#include <dacoexec/numeric.hpp>
#include <dacoexec/result.hpp>
#include <filesystem>
#include <fstream>
#include <ios>
#include <iterator>
#include <limits>
#include <random>
#include <span>
#include <string_view>
#include <vector>

namespace {
namespace numeric = dacoexec::numeric;

auto expect_short_output(dacoexec::result<void> status) -> void
{
  REQUIRE(status.error_if());
  CHECK(*status.error_if() == dacoexec::failure{ dacoexec::errc::capacity_exceeded, dacoexec::field::output });
}

template<class Word> auto check_predictors() -> void
{
  constexpr auto high = std::numeric_limits<Word>::max();
  std::vector<Word> input{ high, 0, 2, 1, high, 0 };
  std::vector<Word> first{ high, 1, 2, high, high - 1, 1 };
  std::vector<Word> second{ high, 1, 1, high - 2, high, 3 };
  std::vector<Word> exclusive_or{ high, high, 2, 3, high - 1, high };
  for (std::size_t count = input.size();; --count) {
    CAPTURE(count, sizeof(Word));
    input.resize(count);
    first.resize(count);
    second.resize(count);
    exclusive_or.resize(count);
    {
      std::vector<Word> actual(first.size());
      REQUIRE(numeric::differences(std::span(input), actual).has_value());
      CHECK(actual == first);
    }
    {
      std::vector<Word> actual(input.size());
      REQUIRE(numeric::inverse_differences(std::span(first), actual).has_value());
      CHECK(actual == input);
    }
    {
      std::vector<Word> actual(second.size());
      REQUIRE(numeric::second_differences(std::span(input), actual).has_value());
      CHECK(actual == second);
    }
    {
      std::vector<Word> actual(input.size());
      REQUIRE(numeric::inverse_second_differences(std::span(second), actual).has_value());
      CHECK(actual == input);
    }
    {
      std::vector<Word> actual(exclusive_or.size());
      REQUIRE(numeric::xor_previous(std::span(input), actual).has_value());
      CHECK(actual == exclusive_or);
    }
    {
      std::vector<Word> actual(input.size());
      REQUIRE(numeric::inverse_xor_previous(std::span(exclusive_or), actual).has_value());
      CHECK(actual == input);
    }
    auto encoded = input;
    REQUIRE(numeric::second_differences(std::span(encoded), encoded).has_value());
    CHECK(encoded == second);
    REQUIRE(numeric::differences(std::span(input), encoded).has_value());
    CHECK(encoded == first);
    REQUIRE(numeric::xor_previous(std::span(input), encoded).has_value());
    CHECK(encoded == exclusive_or);
    if (count != 0) {
      std::vector<Word> short_output(count - 1);
      expect_short_output(numeric::differences(std::span(input), short_output));
      expect_short_output(numeric::second_differences(std::span(input), short_output));
      expect_short_output(numeric::xor_previous(std::span(input), short_output));
      expect_short_output(numeric::inverse_differences(std::span(input), short_output));
      expect_short_output(numeric::inverse_second_differences(std::span(input), short_output));
      expect_short_output(numeric::inverse_xor_previous(std::span(input), short_output));
    }
    auto restored = second;
    REQUIRE(numeric::inverse_second_differences(std::span(restored), restored).has_value());
    CHECK(restored == input);
    REQUIRE(numeric::inverse_differences(std::span(first), restored).has_value());
    CHECK(restored == input);
    REQUIRE(numeric::inverse_xor_previous(std::span(exclusive_or), restored).has_value());
    CHECK(restored == input);
    if (count != 0) {
      auto const small = numeric::inverse_differences(std::span(first), std::span(restored).subspan(1));
      REQUIRE(small.error_if());
      CHECK(*small.error_if() == dacoexec::failure{ dacoexec::errc::capacity_exceeded, dacoexec::field::output });
      CHECK(restored == input);
    }
    if (count == 0) { break; }
  }
}
}// namespace

TEST_CASE("Numeric predictors preserve initial values and wrap in each word width", "[numeric]")
{
  check_predictors<std::uint8_t>();
  check_predictors<std::uint16_t>();
  check_predictors<std::uint32_t>();
  check_predictors<std::uint64_t>();
}

namespace {
using bytes = std::vector<std::byte>;

auto fixture(char const *name) -> bytes
{
  std::ifstream file(std::filesystem::path(DACOEXEC_FIXTURE_DIR) / "numeric" / name, std::ios::binary);
  REQUIRE(file.is_open());
  std::vector<char> const data{ std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>() };
  auto const view = std::as_bytes(std::span(data));
  return { view.begin(), view.end() };
}

auto reject_layout(std::span<std::byte const> input, std::size_t width) -> void
{
  auto const status = dacoexec::detail::numeric::layout(input.size(), width, 0);
  REQUIRE(status.error_if());
  CHECK(*status.error_if() == dacoexec::failure{ dacoexec::errc::invalid_argument, dacoexec::field::limits });
  {
    auto const rejected = numeric::byte_shuffle(input, width, {});
    REQUIRE(rejected.error_if());
    CHECK(*rejected.error_if() == *status.error_if());
  }
  {
    auto const rejected = numeric::byte_unshuffle(input, width, {});
    REQUIRE(rejected.error_if());
    CHECK(*rejected.error_if() == *status.error_if());
  }
  {
    auto const rejected = numeric::bit_shuffle(input, width, {});
    REQUIRE(rejected.error_if());
    CHECK(*rejected.error_if() == *status.error_if());
  }
  {
    auto const rejected = numeric::bit_unshuffle(input, width, {});
    REQUIRE(rejected.error_if());
    CHECK(*rejected.error_if() == *status.error_if());
  }
}
}// namespace

TEST_CASE("Numeric shuffle planes have exact byte and bit order", "[numeric]")
{
  auto const input = fixture("words.bin");
  auto const columns = fixture("bytes.bin");
  auto const planes = fixture("bits.bin");
  constexpr std::size_t width = 2;
  {
    std::vector<std::byte> actual(columns.size());
    REQUIRE(numeric::byte_shuffle(input, width, actual).has_value());
    CHECK(actual == columns);
  }
  {
    std::vector<std::byte> actual(input.size());
    REQUIRE(numeric::byte_unshuffle(columns, width, actual).has_value());
    CHECK(actual == input);
  }
  {
    std::vector<std::byte> actual(planes.size());
    REQUIRE(numeric::bit_shuffle(input, width, actual).has_value());
    CHECK(actual == planes);
  }
  {
    std::vector<std::byte> actual(input.size());
    REQUIRE(numeric::bit_unshuffle(planes, width, actual).has_value());
    CHECK(actual == input);
  }
}

TEST_CASE("Numeric shuffles reject invalid widths even when empty and reject incomplete elements", "[numeric]")
{
  auto const input = fixture("words.bin");
  for (auto width : { std::size_t{ 0 }, std::size_t{ 3 }, std::numeric_limits<std::size_t>::max() }) {
    reject_layout({}, width);
    reject_layout(input, width);
  }
  for (std::size_t width = 2; width <= sizeof(std::uint64_t); width *= 2) {
    for (std::size_t size = 1; size <= input.size(); ++size) {
      if (size % width != 0) { reject_layout(std::span(input).first(size), width); }
    }
  }
}

namespace {
template<class Word>
concept predictable = requires(std::span<Word> input) { numeric::differences(input, input); };
static_assert(!predictable<bool> && !predictable<std::int32_t> && !predictable<float>);

// Treat the same arbitrary input as both originals and residuals. Use a single-pass
// recurrence for each direction, independently of the library.
template<class Word> auto check_word_oracle(std::span<Word const> input) -> void
{
  std::vector<Word> first;
  std::vector<Word> second;
  std::vector<Word> xors;
  std::vector<Word> sums;
  std::vector<Word> double_sums;
  std::vector<Word> cumulative_xors;
  std::uint64_t previous = 0;
  std::uint64_t previous_difference = 0;
  std::uint64_t slope = 0;
  std::uint64_t restored = 0;
  std::uint64_t sum = 0;
  std::uint64_t parity = 0;
  for (std::uint64_t word : input) {
    auto const difference = word - previous;
    first.push_back(static_cast<Word>(difference));
    second.push_back(static_cast<Word>(difference - previous_difference));
    xors.push_back(static_cast<Word>(previous ^ word));
    previous = word;
    if (first.size() == 1) {
      restored = word;
    } else {
      previous_difference = difference;
      slope += word;
      restored += slope;
    }
    sum += word;
    parity ^= word;
    sums.push_back(static_cast<Word>(sum));
    double_sums.push_back(static_cast<Word>(restored));
    cumulative_xors.push_back(static_cast<Word>(parity));
  }
  {
    std::vector<Word> actual(first.size());
    REQUIRE(numeric::differences(input, actual).has_value());
    CHECK(actual == first);
  }
  {
    std::vector<Word> actual(second.size());
    REQUIRE(numeric::second_differences(input, actual).has_value());
    CHECK(actual == second);
  }
  {
    std::vector<Word> actual(xors.size());
    REQUIRE(numeric::xor_previous(input, actual).has_value());
    CHECK(actual == xors);
  }
  {
    std::vector<Word> actual(sums.size());
    REQUIRE(numeric::inverse_differences(input, actual).has_value());
    CHECK(actual == sums);
  }
  {
    std::vector<Word> actual(double_sums.size());
    REQUIRE(numeric::inverse_second_differences(input, actual).has_value());
    CHECK(actual == double_sums);
  }
  {
    std::vector<Word> actual(cumulative_xors.size());
    REQUIRE(numeric::inverse_xor_previous(input, actual).has_value());
    CHECK(actual == cumulative_xors);
  }
}

template<class Word> auto check_random_words() -> void
{
  std::mt19937_64 random;
  constexpr std::size_t count = 1024;
  std::vector<Word> words(count);
  std::ranges::generate(words, [&]() -> Word { return static_cast<Word>(random()); });
  check_word_oracle<Word>(std::span(words).subspan(1));
}

template<class Float, class Word, std::size_t count>
auto check_patterns(std::array<Word, count> const &patterns) -> void
{
  std::vector<Word> words;
  words.reserve(count);
  for (auto bits : patterns) { words.push_back(std::bit_cast<Word>(std::bit_cast<Float>(bits))); }
  REQUIRE(std::ranges::equal(words, patterns));
  check_word_oracle<Word>(words);
  std::vector<Word> residuals(words.size());
  REQUIRE(numeric::xor_previous(std::span(words), residuals).has_value());
  {
    std::vector<Word> actual(words.size());
    REQUIRE(numeric::inverse_xor_previous(std::span(residuals), actual).has_value());
    CHECK(actual == words);
  }
}

// Walk element bytes in storage order and scatter their bits to the destination planes.
// For the inverse, read the corresponding bits from arbitrary plane data.
auto check_shuffle_oracle(std::span<std::byte const> input, std::size_t width) -> void
{
  REQUIRE(dacoexec::detail::numeric::layout(input.size(), width, input.size()).has_value());
  if (!input.empty()) {
    auto const small = dacoexec::detail::numeric::layout(input.size(), width, input.size() - 1);
    REQUIRE(small.error_if());
    CHECK(small.error_if()->code_ == dacoexec::errc::capacity_exceeded);
  }
  constexpr std::size_t group = 8;
  auto const count = input.size() / width;
  auto const complete = count - (count % group);
  bytes columns(input.size());
  bytes rows(input.size());
  bytes planes(input.size());
  bytes elements(input.size());
  for (std::size_t offset = 0; offset < input.size(); ++offset) {
    auto const element = offset / width;
    auto const position = offset % width;
    auto const value = input.subspan(offset).front();
    auto const column = (count * position) + element;
    columns.at(column) = value;
    rows.at(offset) = input.subspan(column).front();
    if (element >= complete) {
      planes.at(offset) = elements.at(offset) = value;
      continue;
    }
    auto const lane = static_cast<std::byte>(1U << (element % group));
    for (std::size_t bit = 0; bit < group; ++bit) {
      auto const mask = static_cast<std::byte>(1U << bit);
      auto const target = ((((element / group) * width) + position) * group) + bit;
      if ((value & mask) != std::byte{}) { planes.at(target) |= lane; }
      if ((input.subspan(target).front() & lane) != std::byte{}) { elements.at(offset) |= mask; }
    }
  }
  bytes byte_encoded(input.size());
  REQUIRE(numeric::byte_shuffle(input, width, byte_encoded).has_value());
  CHECK(byte_encoded == columns);
  if (!input.empty()) {
    auto const short_output = std::span(byte_encoded).subspan(1);
    expect_short_output(numeric::byte_shuffle(input, width, short_output));
    expect_short_output(numeric::byte_unshuffle(input, width, short_output));
  }
  bytes byte_restored(input.size());
  REQUIRE(numeric::byte_unshuffle(input, width, byte_restored).has_value());
  CHECK(byte_restored == rows);
  bytes bit_encoded(input.size());
  REQUIRE(numeric::bit_shuffle(input, width, bit_encoded).has_value());
  CHECK(bit_encoded == planes);
  if (!input.empty()) {
    auto const short_output = std::span(bit_encoded).subspan(1);
    expect_short_output(numeric::bit_shuffle(input, width, short_output));
    expect_short_output(numeric::bit_unshuffle(input, width, short_output));
  }
  bytes bit_restored(input.size());
  REQUIRE(numeric::bit_unshuffle(input, width, bit_restored).has_value());
  CHECK(bit_restored == elements);
}
}// namespace

TEST_CASE("Numeric word predictors match scalar recurrences in both directions", "[numeric]")
{
  check_random_words<std::uint8_t>();
  check_random_words<std::uint16_t>();
  check_random_words<std::uint32_t>();
  check_random_words<std::uint64_t>();
}

TEST_CASE("Numeric words preserve floating-point signs, subnormals, infinities and NaN payloads", "[numeric]")
{
  constexpr std::array<std::uint32_t, 6> singles{ 0, 0x80000000U, 1, 0x7f800000U, 0xff800000U, 0x7fc01234U };
  constexpr std::array<std::uint64_t, 6> doubles{
    0, 0x8000000000000000ULL, 1, 0x7ff0000000000000ULL, 0xfff0000000000000ULL, 0x7ff8000000001234ULL
  };
  check_patterns<float>(singles);
  check_patterns<double>(doubles);
}

TEST_CASE("Numeric shuffles match scalar permutations across group boundaries and offsets", "[numeric]")
{
  constexpr std::size_t alphabet = 256;
  constexpr std::size_t last_count = 17;
  bytes input(alphabet);
  for (std::size_t i = 0; i < alphabet; ++i) { input.at(i) = static_cast<std::byte>(i); }
  std::minstd_rand random;
  bytes noise(alphabet);
  std::ranges::generate(noise, [&]() -> std::byte { return static_cast<std::byte>(random()); });
  constexpr std::string_view text = "ababababababababaaaaaaaaaaaaaaaa";
  for (std::size_t width = 1; width <= sizeof(std::uint64_t); width *= 2) {
    CAPTURE(width);
    check_shuffle_oracle(input, width);
    check_shuffle_oracle(std::as_bytes(std::span(text)), width);
    for (std::size_t count = 0; count <= last_count; ++count) {
      CAPTURE(count);
      check_shuffle_oracle(std::span(noise).subspan(1, count * width), width);
    }
  }
}
