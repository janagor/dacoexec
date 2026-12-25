#include "support/host_io.hpp"
#include <array>
#include <catch2/catch_test_macros.hpp>
#include <cstddef>
#include <dacoexec/decoder.hpp>
#include <dacoexec/detail/codec/count.hpp>
#include <dacoexec/result.hpp>
#include <dacoexec/rle.hpp>
#include <limits>
#include <span>
#include <string>
#include <type_traits>

TEST_CASE("A host read error and a partially accepted write stop delivery", "[decoder]")
{
  using namespace dacoexec::test;
  constexpr std::array input{ std::byte{ 7 }, std::byte{ 8 } };
  std::array<std::byte, 2> page{};
  page_source source{ input, true };
  CHECK(source.read(page) == input.size());
  CHECK(page == input);
  CHECK_THROWS_AS(source.read(page), page_source::read_failure);
  for (auto size : { 0U, 1U }) {
    bounded_sink sink{ std::span(page).first(size) };
    CHECK_THROWS_AS(dacoexec::rle::compress_stream(input, sink), bounded_sink::short_write);
    CHECK(sink.accepted_ == size);
    CHECK(sink.calls_ == 1);
    if (size != 0) { CHECK(page.front() == std::byte{ 'D' }); }
  }
}

namespace {
using namespace dacoexec;

constexpr auto result_contract() -> bool
{
  auto value = result<int>::success(3);
  if (!value.has_value() || *value.value_if() != 3 || value.error_if()) { return false; }
  value = result<int>::fail({ errc::invalid_archive, field::signature, 0 });
  if (value.has_value() || value.value_if() || !value.error_if()->has_offset_ || value.error_if()->bit_offset_ != 0) {
    return false;
  }
  value = result<int>::success(4);
  auto empty = result<void>::success();
  if (!empty.has_value() || empty.error_if()) { return false; }
  empty = result<void>::fail({ errc::invalid_state, field::session });
  return !empty.has_value() && !empty.error_if()->has_offset_ && *value.value_if() == 4;
}

static_assert(result_contract());
static_assert(!result_value<int &> && !result_value<std::string> && !result_value<failure>);
static_assert(!result_value<std::array<std::byte, 1024>>);
static_assert(!std::is_default_constructible_v<failure>);
static_assert(std::is_trivially_copyable_v<result<int>> && std::is_trivially_copyable_v<result<void>>);
static_assert(std::is_nothrow_copy_assignable_v<result<int>> && std::is_nothrow_move_constructible_v<result<int>>);
static_assert(noexcept(result<int>::success(1).value_if()) && noexcept(result<void>::success().error_if()));
}// namespace

TEST_CASE("Checked counts preserve their previous value on overflow", "[decoder]")
{
  using namespace dacoexec::detail::codec;
  constexpr auto maximum = std::numeric_limits<std::uint64_t>::max();
  std::uint64_t total = 0;
  CHECK(advance_count(total, 0, field::input).has_value());
  CHECK(advance_count(total, maximum, field::input).has_value());
  auto overflow = advance_count(total, 1, field::input);
  REQUIRE(overflow.error_if());
  CHECK(overflow.error_if()->code_ == errc::numeric_overflow);
  CHECK(total == maximum);
  total -= 8;
  CHECK(advance_bytes_as_bits(total, 1).has_value());
  CHECK_FALSE(advance_bytes_as_bits(total, 1).has_value());
  CHECK(total == maximum);
  total = 0;
  CHECK_FALSE(advance_bytes_as_bits(total, maximum / 8 + 1).has_value());
  CHECK(total == 0);
}
