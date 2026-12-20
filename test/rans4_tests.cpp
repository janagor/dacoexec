#include <algorithm>
#include <array>
#include <catch2/catch_test_macros.hpp>
#include <cstddef>
#include <cstdint>
#include <dacoexec/detail/ans/rans/state.hpp>
#include <dacoexec/detail/model/frequency_model.hpp>
#include <span>
#include <vector>

// Explicit wire constants and independent test distributions.
// NOLINTBEGIN(cppcoreguidelines-avoid-magic-numbers,readability-magic-numbers)
namespace {
namespace rans = dacoexec::detail::ans::rans;
using byte_model = dacoexec::detail::model::frequency_model<256>;

// Determine emission by trying the unbounded forward mapping. Keep every
// intermediate state observable by checking the payload of each suffix.
void check_trace(std::span<std::byte const> input, unsigned precision)
{
  auto const total = 1U << precision;
  byte_model const model({ total - 1, 1 }, precision);
  std::array<std::uint64_t, 4> states{};
  states.fill(8388608);
  std::vector<std::byte> stack;
  auto index = input.size();
  for (;;) {
    std::vector<std::byte> expected;
    for (std::size_t lane = 0; lane < 4; ++lane) {
      auto state = states.at((index + lane) % 4);
      for (int octet = 0; octet < 4; ++octet) {
        expected.push_back(static_cast<std::byte>(state % 256));
        state /= 256;
      }
    }
    expected.insert(expected.end(), stack.rbegin(), stack.rend());
    CAPTURE(index, precision);
    REQUIRE(rans::encode<4>(input.subspan(index), model) == expected);
    if (index == 0) { break; }
    --index;
    auto &state = states.at(index % 4);
    bool const rare = input.subspan(index).front() == std::byte{ 1 };
    auto const frequency = rare ? 1U : total - 1;
    auto const start = rare ? total - 1 : 0U;
    auto const next = [&] { return state / frequency * total + start + state % frequency; };
    while (next() >= 2147483648ULL) {
      stack.push_back(static_cast<std::byte>(state % 256));
      state /= 256;
    }
    state = next();
  }
}
}// namespace

TEST_CASE("Four rANS lanes follow an independent scalar trace at every step", "[ans][rans4]")
{
  for (auto precision : { 1U, 12U, 16U }) {
    std::vector<std::byte> input(513);
    for (std::size_t i = 0; i < input.size(); ++i) {
      if (i % 23 == 0 || i < 17) { input.at(i) = std::byte{ 1 }; }
    }
    check_trace(std::span{ input }.first(17), precision);
    check_trace(input, precision);
  }
}

// NOLINTEND(cppcoreguidelines-avoid-magic-numbers,readability-magic-numbers)
