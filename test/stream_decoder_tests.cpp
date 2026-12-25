#include <array>
#include <catch2/catch_test_macros.hpp>
#include <cstddef>
#include <cstdint>
#include <dacoexec/detail/codec/step.hpp>
#include <dacoexec/detail/deflate/input_bits.hpp>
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
