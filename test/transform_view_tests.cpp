#include "error_test_utils.hpp"
#include "support/stream_cases.hpp"
#include <algorithm>
#include <array>
#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers.hpp>
#include <concepts>
#include <cstddef>
#include <dacoexec/deflate.hpp>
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
using dacoexec::exception;
using dacoexec::test::error_is;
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

TEST_CASE("Byte normalization and MTF accept explicitly convertible proxy references", "[transform-views]")
{
  auto source = std::ranges::subrange(proxy_iterator{}, std::default_sentinel);
  bytes const expected{ std::byte{ 1 }, std::byte{ 2 }, std::byte{ 3 } };
  CHECK(collect(source | dv::bytes()) == expected);
  CHECK(collect(source | dv::encode::mtf()) == dacoexec::mtf::encode(expected));
  CHECK(collect(source | dv::decode::mtf()) == dacoexec::mtf::decode(expected));
}

TEST_CASE("Byte blocks stage only the requested vectors and preserve the short tail", "[transform-views]")
{
  CHECK_THROWS_MATCHES(dv::blocks(0), exception, error_is(errc::invalid_argument));
  CHECK(collect(std::string{} | dv::blocks(2)).empty());
  auto const input = std::string("abcde");
  std::size_t reads = 0;
  auto source = input | std::views::transform([&reads](char value) -> char {
    ++reads;
    return value;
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
  auto tail = std::move(owner) | std::views::join;
  CHECK(collect(tail) == collect(std::string("cde") | dv::bytes()));
  CHECK(first == collect(std::string("ab") | dv::bytes()));
  CHECK(collect(std::string("abcd") | dv::blocks(2)).size() == 2);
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
  CHECK(collect(dv::encode::mtf()(input)) == dacoexec::mtf::encode(normalized));
  CHECK(collect(input | dv::encode::mtf() | dv::decode::mtf()) == normalized);
  CHECK(collect(bytes{} | dv::decode::mtf()).empty());
}

TEST_CASE("BWT preserves block boundaries, primary indices and invalid-row failures", "[transform-views]")
{
  static_assert(!std::invocable<decltype(dv::encode::bwt()), bytes>);
  static_assert(!std::invocable<decltype(dv::decode::bwt()), std::vector<bytes>>);
  constexpr std::size_t size = 6;
  auto const text = std::string("banana banana");
  auto indexed = collect(text | dv::blocks(size) | dv::encode::bwt());
  REQUIRE(indexed.size() == 3);
  CHECK(indexed.front().last_column_ == collect(std::string("nnbaaa") | dv::bytes()));
  CHECK(indexed.front().primary_index_ == 3);
  CHECK(collect(dv::decode::bwt()(indexed)) == collect(text | dv::blocks(size)));
  CHECK(collect(text | dv::blocks(size) | dv::encode::bwt() | dv::decode::bwt() | std::views::join | dv::encode::mtf()
                | dv::decode::mtf())
        == collect(text | dv::bytes()));
  std::vector<bytes> const empty_block(1);
  CHECK(collect(empty_block | dv::encode::bwt() | dv::decode::bwt()) == empty_block);
  indexed.back().primary_index_ = 1;
  CHECK(collect(indexed | dv::decode::bwt() | std::views::take(2)).size() == 2);
  auto malformed = indexed | dv::decode::bwt();
  CHECK_THROWS_MATCHES(collect(malformed), exception, error_is(errc::invalid_argument));
  CHECK(malformed.begin() == malformed.end());
}

TEST_CASE("Transform views propagate source failures and stop permanently", "[transform-views]")
{
  auto failing = std::string("a") | std::views::transform([](char) -> char { throw std::runtime_error("source"); });
  auto encoded = std::move(failing) | dv::encode::mtf();
  CHECK_THROWS_AS(collect(encoded), std::runtime_error);
  CHECK(encoded.begin() == encoded.end());
}

TEST_CASE("Raw DEFLATE views match the codec across partial and exact blocks", "[transform-views][deflate]")
{
  static_assert(!std::invocable<decltype(dv::encode::deflate()), std::vector<int>>);
  constexpr std::size_t oversized = 65536;
  CHECK_THROWS_MATCHES(dv::encode::deflate({ .block_size_ = 0 }), exception, error_is(errc::invalid_argument));
  CHECK_THROWS_MATCHES(dv::encode::deflate({ .block_size_ = oversized }), exception, error_is(errc::invalid_argument));
  CHECK(collect(bytes{} | dv::encode::deflate()) == bytes{ std::byte{ 3 }, std::byte{} });
  CHECK(dacoexec::test::valid_stream<dacoexec::deflate::decoder>(
    bytes{} | dv::encode::deflate(), { .max_output_bytes_ = 0 })
      .empty());
  constexpr std::size_t block_size = 4096;
  std::string const plain(block_size * 2, 'a');
  for (auto size : { block_size, block_size + 1, oversized - 1 }) {
    dacoexec::deflate::stream_options const options{ .block_size_ = size };
    auto const encoded = collect(dv::encode::deflate(options)(plain));
    CHECK(encoded == dacoexec::deflate::compress(plain, options));
    CHECK(dacoexec::test::valid_stream<dacoexec::deflate::decoder>(encoded, { .max_output_bytes_ = plain.size() })
          == collect(plain | dv::bytes()));
  }
  std::istringstream input("single-pass");
  auto stream = std::ranges::subrange(std::istreambuf_iterator<char>(input), std::istreambuf_iterator<char>{});
  CHECK(dacoexec::test::valid_stream<dacoexec::deflate::decoder>(stream | dv::encode::deflate({ .block_size_ = 1 }))
        == collect(std::string("single-pass") | dv::bytes()));
}

TEST_CASE("Raw DEFLATE encoding suspends at block boundaries", "[transform-views][deflate]")
{
  std::size_t reads = 0;
  auto source = std::string("abcdef") | std::views::transform([&reads](char value) -> char {
    ++reads;
    return value;
  });
  auto encoded = std::move(source) | dv::encode::deflate({ .block_size_ = 3 });
  auto cursor = encoded.begin();
  CHECK(reads == 0);
  auto const first = *cursor;
  CHECK(reads == 3);
  auto owner = std::move(encoded);
  CHECK(*owner.begin() == first);
  CHECK(collect(owner) == dacoexec::deflate::compress(std::string("abcdef"), { .block_size_ = 3 }));
  CHECK(cursor == owner.end());
}
