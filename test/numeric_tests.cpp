#include "error_test_utils.hpp"
#include <catch2/catch_message.hpp>
#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers.hpp>
#include <cstddef>
#include <cstdint>
#include <dacoexec/error.hpp>
#include <dacoexec/numeric.hpp>
#include <filesystem>
#include <fstream>
#include <ios>
#include <iterator>
#include <limits>
#include <span>
#include <vector>

namespace {
namespace numeric = dacoexec::numeric;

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
    CHECK(numeric::differences(std::span(input)) == first);
    CHECK(numeric::inverse_differences(std::span(first)) == input);
    CHECK(numeric::second_differences(std::span(input)) == second);
    CHECK(numeric::inverse_second_differences(std::span(second)) == input);
    CHECK(numeric::xor_previous(std::span(input)) == exclusive_or);
    CHECK(numeric::inverse_xor_previous(std::span(exclusive_or)) == input);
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
  auto const invalid = dacoexec::test::error_is(dacoexec::errc::invalid_argument);
  CHECK_THROWS_MATCHES(numeric::byte_shuffle(input, width), dacoexec::exception, invalid);
  CHECK_THROWS_MATCHES(numeric::byte_unshuffle(input, width), dacoexec::exception, invalid);
  CHECK_THROWS_MATCHES(numeric::bit_shuffle(input, width), dacoexec::exception, invalid);
  CHECK_THROWS_MATCHES(numeric::bit_unshuffle(input, width), dacoexec::exception, invalid);
}
}// namespace

TEST_CASE("Numeric shuffle planes have exact byte and bit order", "[numeric]")
{
  auto const input = fixture("words.bin");
  auto const columns = fixture("bytes.bin");
  auto const planes = fixture("bits.bin");
  constexpr std::size_t width = 2;
  CHECK(numeric::byte_shuffle(input, width) == columns);
  CHECK(numeric::byte_unshuffle(columns, width) == input);
  CHECK(numeric::bit_shuffle(input, width) == planes);
  CHECK(numeric::bit_unshuffle(planes, width) == input);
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
