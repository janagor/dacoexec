#include "support/archive_cases.hpp"
#include <catch2/catch_test_macros.hpp>
#include <dacoexec/ans_decoder.hpp>
#include <dacoexec/views.hpp>

#include <algorithm>
#include <concepts>
#include <cstddef>
#include <cstdint>
#include <dacoexec/ans.hpp>
#include <dacoexec/error.hpp>
#include <iterator>
#include <ranges>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace {
namespace dv = dacoexec::views;
constexpr std::size_t block_size = 7;
constexpr std::size_t archive_header_size = 8;
constexpr std::size_t alphabet_size = 256;
constexpr std::size_t lazy_sample_size = 30;
constexpr std::size_t compressed_sample_size = 2048;

template<std::ranges::input_range R> auto collect(R &&range) -> std::vector<std::byte>
{
  std::vector<std::byte> output;
  std::ranges::copy(std::forward<R>(range), std::back_inserter(output));
  return output;
}

template<class Function> auto with_codecs(Function function, std::size_t selected_block_size = block_size) -> void
{
  for (auto coder : { dacoexec::ans::entropy_coder::rans, dacoexec::ans::entropy_coder::tans }) {
    function(dv::encode::ans({ .block_size_ = selected_block_size, .coder_ = coder }),

      [coder, selected_block_size](auto &source) -> auto {
        return dacoexec::ans::compress(source, { .block_size_ = selected_block_size, .coder_ = coder });
      });
  }
}

template<class R>
concept archive_source = requires(R &&source) { dv::encode::ans()(std::forward<R>(source)); };
static_assert(archive_source<std::vector<std::byte> &>);
static_assert(archive_source<std::vector<char> &>);
static_assert(archive_source<std::vector<signed char> &>);
static_assert(archive_source<std::vector<unsigned char> &>);
static_assert(archive_source<std::vector<char8_t> &>);
static_assert(!archive_source<std::vector<int> &>);
static_assert(!archive_source<std::vector<bool> &>);
static_assert(!archive_source<std::vector<char16_t> &>);
static_assert(!archive_source<int>);

// Unsized, non-common input range with observable cursor acquisition and advancement.
class observed_view : public std::ranges::view_interface<observed_view>
{
public:
  struct counters
  {
    std::size_t begins_ = 0;
    std::size_t reads_ = 0;
    std::size_t advances_ = 0;
    std::size_t fail_at_ = SIZE_MAX;
    bool fail_begin_ = false;
    bool fail_increment_ = false;
    bool fail_compare_ = false;
  };

  observed_view(std::string const &source, counters &counts) : source_(&source), counts_(&counts) {}

  observed_view(observed_view const &) = delete;
  auto operator=(observed_view const &) -> observed_view & = delete;
  ~observed_view() = default;
  observed_view(observed_view &&) = default;
  auto operator=(observed_view &&) -> observed_view & = default;

  struct character_proxy
  {
    char value_;

    operator char() const { return value_; }// NOLINT(google-explicit-constructor,hicpp-explicit-conversions)
  };

  struct iterator
  {
    using value_type = char;
    using difference_type = std::ptrdiff_t;
    using iterator_concept = std::input_iterator_tag;
    std::string const *source_;
    counters *counts_;
    std::size_t index_ = 0;

    auto operator*() const -> character_proxy
    {
      if (index_ == counts_->fail_at_) { throw std::runtime_error("source failure"); }
      ++counts_->reads_;
      return { source_->at(index_) };
    }

    auto operator++() -> iterator &
    {
      if (counts_->fail_increment_) { throw std::runtime_error("increment failure"); }
      ++counts_->advances_;
      ++index_;
      return *this;
    }

    auto operator++(int) -> void { ++*this; }

    friend auto operator==(iterator const &cursor, [[maybe_unused]] std::default_sentinel_t sentinel) -> bool
    {
      if (cursor.counts_->fail_compare_) { throw std::runtime_error("comparison failure"); }
      return cursor.index_ == cursor.source_->size();
    }
  };

  auto begin() -> iterator
  {
    if (counts_->fail_begin_) { throw std::runtime_error("begin failure"); }
    ++counts_->begins_;
    return { .source_ = source_, .counts_ = counts_ };
  }

  // cppcheck-suppress functionStatic
  // NOLINTNEXTLINE(readability-convert-member-functions-to-static)
  [[nodiscard]] auto end() const -> std::default_sentinel_t { return {}; }

private:
  std::string const *source_;
  counters *counts_;
};
}// namespace

TEST_CASE("Archive views preserve archive bytes and compose", "[archive_views]")
{
  with_codecs([](auto encode, auto compress) -> void {
    for (std::size_t const size : { std::size_t{ 0 },
           std::size_t{ 1 },
           block_size,
           block_size + 1,
           block_size * 2,
           lazy_sample_size + 1,
           compressed_sample_size }) {
      for (bool const varied : { false, true }) {
        std::string input(size, 'a');
        if (varied) {
          for (std::size_t index = 0; index < size; ++index) {
            input.at(index) = static_cast<char>(index % alphabet_size);
          }
        }
        auto archive = input | encode;
        using view_type = decltype(archive);
        STATIC_REQUIRE(std::ranges::view<view_type>);
        STATIC_REQUIRE(std::ranges::input_range<view_type>);
        STATIC_REQUIRE_FALSE(std::ranges::forward_range<view_type>);
        STATIC_REQUIRE_FALSE(std::ranges::sized_range<view_type>);
        STATIC_REQUIRE_FALSE(std::ranges::borrowed_range<view_type>);
        STATIC_REQUIRE_FALSE(std::ranges::range<view_type const>);
        STATIC_REQUIRE(std::same_as<std::ranges::range_value_t<view_type>, std::byte>);
        STATIC_REQUIRE(std::same_as<std::ranges::range_reference_t<view_type>, std::byte>);
        auto expected = compress(input);
        CHECK(collect(archive) == expected);
        auto const plain = dacoexec::test::valid_archive<dacoexec::ans::decoder>(expected);
        CHECK(std::ranges::equal(plain, std::as_bytes(std::span(input))));
      }
    }
  });
}

TEST_CASE("Archive encoding views read only when a frame is needed", "[archive_views]")
{
  with_codecs([](auto encode, auto compress) -> void {
    std::string input(lazy_sample_size, 'x');
    observed_view::counters counts;
    auto view = encode(observed_view{ input, counts });
    CHECK(counts.begins_ == 0);
    auto cursor = view.begin();
    CHECK(counts.begins_ == 0);
    auto copy = cursor;
    auto byte = *cursor;
    CHECK(*copy == byte);
    CHECK(*view.begin() == byte);
    CHECK(counts.reads_ == 0);
    // Both current formats have an eight-byte archive header.
    for (unsigned index = 0; index < archive_header_size; ++index) { ++cursor; }
    CHECK(counts.begins_ == 0);
    CHECK(counts.reads_ == 0);
    CHECK(*copy == *cursor);
    CHECK(counts.begins_ == 1);
    CHECK(counts.reads_ == block_size);
    CHECK(counts.advances_ == block_size);
    auto moved = std::move(view);
    // Moved-from emptiness is part of the view contract.
    // NOLINTNEXTLINE(bugprone-use-after-move,hicpp-invalid-access-moved)
    CHECK(view.begin() == view.end());
    CHECK(*cursor == *moved.begin());
    auto expected = compress(input);
    auto remaining = collect(moved);
    CHECK(std::ranges::equal(remaining, expected | std::views::drop(archive_header_size)));
    CHECK(cursor == moved.end());
    CHECK(counts.begins_ == 1);
    CHECK(counts.reads_ == input.size());
  });
}
