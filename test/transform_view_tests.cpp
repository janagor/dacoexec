#include "support/block_view.hpp"
#include <algorithm>
#include <array>
#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers.hpp>
#include <concepts>
#include <cstddef>
#include <dacoexec/bwt.hpp>
#include <dacoexec/error.hpp>
#include <dacoexec/mtf.hpp>
#include <dacoexec/views.hpp>
#include <iterator>
#include <ranges>
#include <sstream>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace {
namespace dv = dacoexec::views;
using dacoexec::errc;
using bytes = std::vector<std::byte>;

template<std::ranges::input_range R> auto collect(R &&source) -> std::vector<std::ranges::range_value_t<R>>
{
  std::vector<std::ranges::range_value_t<R>> result;
  std::ranges::copy(std::forward<R>(source), std::back_inserter(result));
  return result;
}

// The common reference is the proxy. Conversion back to the range's
// declared byte type requires an explicit cast.
struct character_proxy
{
  char value_;

  // NOLINTNEXTLINE(google-explicit-constructor,hicpp-explicit-conversions)
  character_proxy(char value) : value_(value) {}

  explicit operator char() const { return value_; }
};

struct proxy_iterator
{
  using value_type = char;
  using difference_type = std::ptrdiff_t;
  using iterator_concept = std::input_iterator_tag;

  char value_ = 1;

  auto operator*() const -> character_proxy { return value_; }

  auto operator++() -> proxy_iterator &
  {
    ++value_;
    return *this;
  }

  auto operator++(int) -> void { ++*this; }

  auto operator==([[maybe_unused]] std::default_sentinel_t sentinel) const -> bool { return value_ == 4; }
};

static_assert(std::input_iterator<proxy_iterator>);
static_assert(!std::invocable<decltype(dv::bytes()), std::vector<int>>);
static_assert(!std::invocable<decltype(dacoexec::test::split_bytes(2)), std::vector<bool>>);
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

TEST_CASE("Byte normalization and MTF accept explicitly convertible proxy references", "[transform-views]")
{
  auto source = std::ranges::subrange(proxy_iterator{}, std::default_sentinel);
  bytes const expected{ std::byte{ 1 }, std::byte{ 2 }, std::byte{ 3 } };
  CHECK(collect(source | dv::bytes()) == expected);
  bytes ranks(expected.size());
  REQUIRE(dacoexec::mtf::encode(expected, ranks).has_value());
  CHECK(collect(source | dv::encode::mtf()) == ranks);
  bytes symbols(expected.size());
  REQUIRE(dacoexec::mtf::decode(expected, symbols).has_value());
  CHECK(collect(source | dv::decode::mtf()) == symbols);
}

TEST_CASE("Byte blocks stage only the requested vectors and preserve the short tail", "[transform-views]")
{
  auto const invalid = dv::blocks(0);
  REQUIRE(invalid.error_if());
  CHECK(invalid.error_if()->code_ == errc::invalid_argument);
  CHECK(collect(std::string{} | dacoexec::test::split_bytes(2)).empty());
  auto const input = std::string("abcde");
  std::size_t reads = 0;
  auto source = input | std::views::transform([&reads](char value) -> char {
    ++reads;
    return value;
  });
  CHECK(collect(source | dacoexec::test::split_bytes(2) | std::views::take(0)).empty());
  auto blocks = dacoexec::test::split_bytes(2)(source);
  static_assert(std::same_as<std::ranges::range_value_t<decltype(blocks)>, bytes>);
  static_assert(!std::ranges::forward_range<decltype(blocks)>);
  auto cursor = blocks.begin();
  CHECK(reads == 0);
  auto first = std::ranges::iter_move(cursor);
  ++cursor;
  CHECK(reads == 2);
  auto owner = std::move(blocks);
  CHECK(*cursor == collect(std::string("cd") | dv::bytes()));
  auto tail = std::move(owner) | std::views::join;
  CHECK(collect(tail) == collect(std::string("cde") | dv::bytes()));
  CHECK(first == collect(std::string("ab") | dv::bytes()));
  CHECK(collect(std::string("abcd") | dacoexec::test::split_bytes(2)).size() == 2);
}

TEST_CASE("MTF advances its permutation exactly once per demanded symbol", "[transform-views]")
{
  static_assert(!std::invocable<decltype(dv::encode::mtf()), std::vector<int>>);
  auto const input = std::array<unsigned char, 4>{ 2, 2, 1, 2 };
  std::size_t reads = 0;
  auto source = input | std::views::transform([&reads](unsigned char value) -> unsigned char {
    ++reads;
    return value;
  });
  auto view = source | dv::encode::mtf();
  auto cursor = view.begin();
  auto alias = cursor;
  CHECK(reads == 0);
  CHECK(*cursor == std::byte{ 2 });
  CHECK(*alias == std::byte{ 2 });
  ++cursor;
  CHECK(reads == 1);
  auto owner = std::move(view);
  CHECK(*alias == std::byte{ 0 });
  CHECK(collect(owner) == bytes{ std::byte{ 0 }, std::byte{ 2 }, std::byte{ 1 } });
  CHECK(reads == input.size());
  auto const normalized = collect(input | dv::bytes());
  bytes ranks(normalized.size());
  REQUIRE(dacoexec::mtf::encode(normalized, ranks).has_value());
  CHECK(collect(dv::encode::mtf()(input)) == ranks);
  CHECK(collect(input | dv::encode::mtf() | dv::decode::mtf()) == normalized);
  CHECK(collect(bytes{} | dv::decode::mtf()).empty());
}

TEST_CASE("BWT transforms one checked block at a time", "[transform-views]")
{
  constexpr std::size_t size = 6;
  auto const text = std::string("banana banana");
  bytes scratch(dacoexec::bwt::workspace_size(size));
  bytes restored;
  for (auto const &block : text | dacoexec::test::split_bytes(size)) {
    bytes column(block.size());
    auto const row = dacoexec::bwt::transform(block, column);
    REQUIRE(row.value_if());
    if (restored.empty()) {
      CHECK(column == collect(std::string("nnbaaa") | dv::bytes()));
      CHECK(*row.value_if() == 3);
    }
    bytes output(block.size());
    REQUIRE(dacoexec::bwt::inverse(column, *row.value_if(), output, scratch).has_value());
    restored.insert(restored.end(), output.begin(), output.end());
  }
  CHECK(restored == collect(text | dv::bytes()));
}

TEST_CASE("Transform views propagate source failures and stop permanently", "[transform-views]")
{
  auto failing = std::string("a") | std::views::transform([](char) -> char { throw std::runtime_error("source"); });
  auto encoded = std::move(failing) | dv::encode::mtf();
  CHECK_THROWS_AS(collect(encoded), std::runtime_error);
  CHECK(encoded.begin() == encoded.end());
}
