#include <algorithm>
#include <array>
#include <catch2/catch_test_macros.hpp>
#include <cstddef>
#include <cstdint>
#include <dacoexec/detail/codec/step.hpp>
#include <dacoexec/detail/deflate/decode_table.hpp>
#include <dacoexec/detail/deflate/input_bits.hpp>
#include <dacoexec/detail/deflate/matches.hpp>
#include <dacoexec/detail/lz77/window.hpp>
#include <dacoexec/result.hpp>
#include <limits>
#include <span>

namespace {
namespace raw = dacoexec::detail::deflate;
namespace codec = dacoexec::detail::codec;
using dacoexec::field;
using dacoexec::errc;
using dacoexec::failure;
}// namespace

TEST_CASE("Low-bit DEFLATE fields preserve logical starts across split input", "[stream-decoder]")
{
  constexpr std::array wire{ std::byte{ 0x63 }, std::byte{ 0xad }, std::byte{ 0xee } };
  constexpr unsigned pattern = 0xad63;
  for (unsigned width = 0; width <= raw::max_field_bits; ++width) {
    raw::input_bits bits;
    codec::session state;
    state.reset();
    REQUIRE(state.begin(1, false, 1).has_value());
    codec::step_io pages{ state, std::span(wire).first(1), {} };
    auto next = bits.read(pages, width, field::input);
    REQUIRE(next.has_value());
    if (width > raw::octet) {
      REQUIRE_FALSE(next.value_if()->has_value());
      CHECK(state.progress_.bit_offset_ == 0);
      CHECK(state.progress_.input_bytes_ == 1);
      pages.input_ = std::span(wire).subspan(1);
      REQUIRE(state.begin(pages.input_.size(), true, 1).has_value());
      next = bits.read(pages, width, field::input);
    }
    REQUIRE(next.has_value());
    CHECK(*next.value_if() == (pattern & ((1U << width) - 1)));
    CHECK(state.progress_.bit_offset_ == width);
    REQUIRE(bits.align(pages).has_value());
    CHECK(state.progress_.bit_offset_ == state.progress_.input_bytes_ * raw::octet);
    CHECK(state.progress_.input_bytes_ <= 2);
  }
  raw::input_bits bits;
  codec::session state;
  state.reset();
  REQUIRE(state.begin(1, true, 1).has_value());
  codec::step_io pages{ state, std::span(wire).first(1), {} };
  CHECK(bits.read(pages, 17, field::input).error_if()->code_ == errc::invalid_argument);
  CHECK(*bits.read(pages, 16, field::input).error_if() == failure{ errc::truncated_input, field::input, 8 });
  state.reset();
  bits = {};
  pages.input_ = wire;
  REQUIRE(state.begin(wire.size(), true, 1).has_value());
  constexpr auto maximum = std::numeric_limits<std::uint64_t>::max();
  state.progress_.bit_offset_ = maximum - 1;
  CHECK(bits.read(pages, 2, field::input).error_if()->code_ == errc::numeric_overflow);
  CHECK(state.progress_.bit_offset_ == maximum - 1);
}

TEST_CASE("Checked extensions and overlapping DEFLATE window", "[stream-decoder]")
{
  namespace lz = dacoexec::detail::lz77;
  CHECK(*raw::length_ranges.expand(285, 0, field::match_length, 0).value_if() == 258);
  CHECK_FALSE(raw::length_ranges.expand(284, 31, field::match_length, 0).has_value());
  CHECK_FALSE(raw::length_ranges.lookup(286, field::match_length, 0).has_value());
  CHECK_FALSE(raw::distance_ranges.lookup(30, field::match_distance, 0).has_value());
  lz::inflate_window window;
  CHECK_FALSE(window.valid(1, 3, 3));
  constexpr auto value = std::byte{ 1 };
  window.push(value);
  CHECK_FALSE(window.valid(0, 3, 3));
  CHECK_FALSE(window.valid(2, 3, 3));
  std::array<std::byte, lz::max_length> buffer{};
  auto output = std::span(buffer).subspan(0);
  auto emit = [&](std::byte byte) noexcept -> void {
    output.front() = byte;
    output = output.subspan(1);
  };
  REQUIRE(window.checked_copy(1, buffer.size(), buffer.size(), emit).has_value());
  CHECK(std::ranges::all_of(buffer, [](auto byte) -> bool { return byte == value; }));
  for (std::size_t i = 0; i < lz::window_size; ++i) { window.push(static_cast<std::byte>(i)); }
  output = buffer;
  REQUIRE(window.checked_copy(lz::window_size, 3, 3, emit).has_value());
  CHECK(buffer.front() == std::byte{});
  CHECK(buffer.at(2) == std::byte{ 2 });
  window.reset();
  CHECK_FALSE(window.valid(1, 3, 3));
}

TEST_CASE("Strict DEFLATE tables reject incomplete and reserved branches", "[stream-decoder]")
{
  using raw::alphabet;
  raw::decode_table table;
  constexpr std::array over{ 1U, 1U, 1U };
  constexpr std::array incomplete{ 2U, 2U };
  constexpr std::array singleton{ 1U };
  CHECK_FALSE(table.build(alphabet::distance, over).has_value());
  CHECK_FALSE(table.build(alphabet::distance, incomplete).has_value());
  CHECK_FALSE(table.build(alphabet::literal_length, singleton).has_value());
  CHECK_FALSE(table.build(alphabet::code_length, singleton).has_value());
  REQUIRE(table.build(alphabet::distance, {}).has_value());
  raw::codeword prefix;
  CHECK_FALSE(table.extend(prefix, 0).has_value());
  REQUIRE(table.build(alphabet::distance, singleton).has_value());
  CHECK(**table.extend(prefix, 0).value_if() == 0);
  CHECK_FALSE(table.extend(prefix, 1).has_value());
  static_assert(!raw::fixed_literal_table.empty() && !raw::fixed_distance_table.empty());
}
