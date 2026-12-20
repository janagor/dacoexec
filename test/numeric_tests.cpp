#include <catch2/catch_message.hpp>
#include <catch2/catch_test_macros.hpp>
#include <cstddef>
#include <cstdint>
#include <dacoexec/numeric.hpp>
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
