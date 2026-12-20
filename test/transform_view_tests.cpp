#include "error_test_utils.hpp"
#include <algorithm>
#include <array>
#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers.hpp>
#include <concepts>
#include <cstddef>
#include <dacoexec/error.hpp>
#include <dacoexec/views.hpp>
#include <iterator>
#include <ranges>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace {
namespace dv = dacoexec::views;
using dacoexec::errc;
using dacoexec::exception;
using dacoexec::test::error_is;
using bytes = std::vector<std::byte>;

template<std::ranges::input_range R> auto collect(R &&source) -> std::vector<std::ranges::range_value_t<R>>
{
  std::vector<std::ranges::range_value_t<R>> result;
  std::ranges::copy(std::forward<R>(source), std::back_inserter(result));
  return result;
}

static_assert(!std::invocable<decltype(dv::bytes()), std::vector<int>>);
static_assert(!std::invocable<decltype(dv::blocks(2)), std::vector<bool>>);
static_assert((std::array{ 'a' } | dv::bytes()).front() == std::byte{ 'a' });
}// namespace

TEST_CASE("Byte normalization preserves high bits across compatible elements", "[transform-views]")
{
  constexpr unsigned char high = 255;
  bytes const expected{ std::byte{ high } };
  CHECK(collect(dv::bytes()(std::array<signed char, 1>{ -1 })) == expected);
  CHECK(collect(std::array{ high } | dv::bytes()) == expected);
  CHECK(collect(std::array<char8_t, 1>{ high } | dv::bytes()) == expected);
  CHECK(collect(expected | dv::bytes()) == expected);
}

TEST_CASE("Byte blocks stage only the requested vectors and preserve the short tail", "[transform-views]")
{
  CHECK_THROWS_MATCHES(dv::blocks(0), exception, error_is(errc::invalid_argument));
  CHECK(collect(std::string{} | dv::blocks(2)).empty());
  auto const input = std::string("abcde");
  std::size_t reads = 0;
  auto source = input | std::views::transform([&reads](char c) -> char {
    ++reads;
    return c;
  });
  CHECK(collect(source | dv::blocks(2) | std::views::take(0)).empty());
  auto blocks = dv::blocks(2)(source);
  static_assert(std::same_as<std::ranges::range_value_t<decltype(blocks)>, bytes>);
  static_assert(!std::ranges::forward_range<decltype(blocks)>);
  auto cursor = blocks.begin();
  CHECK(reads == 0);
  auto first = std::ranges::iter_move(cursor);
  ++cursor;
  CHECK(reads == 2);
  auto owner = std::move(blocks);
  CHECK(*cursor == collect(std::string("cd") | dv::bytes()));
  CHECK(collect(std::move(owner) | std::views::join) == collect(std::string("cde") | dv::bytes()));
  CHECK(first == collect(std::string("ab") | dv::bytes()));
  CHECK(collect(std::string("abcd") | dv::blocks(2)).size() == 2);
}
