#include "support/stream_schedules.hpp"
#include <algorithm>
#include <array>
#include <catch2/catch_message.hpp>
#include <catch2/catch_test_macros.hpp>
#include <cstddef>
#include <cstdint>
#include <dacoexec/decoder.hpp>
#include <dacoexec/deflate_decoder.hpp>
#include <dacoexec/detail/codec/step.hpp>
#include <dacoexec/detail/deflate/decode_table.hpp>
#include <dacoexec/detail/deflate/input_bits.hpp>
#include <dacoexec/detail/deflate/matches.hpp>
#include <dacoexec/detail/deflate/payload.hpp>
#include <dacoexec/detail/deflate/stream_decoder.hpp>
#include <dacoexec/detail/gzip/header_reader.hpp>
#include <dacoexec/detail/gzip/input_stream.hpp>
#include <dacoexec/detail/lz77/window.hpp>
#include <dacoexec/detail/zlib/input_stream.hpp>
#include <dacoexec/errc.hpp>
#include <dacoexec/result.hpp>
#include <limits>
#include <span>
#include <vector>

// NOLINTBEGIN(cppcoreguidelines-avoid-magic-numbers,readability-magic-numbers) Exact RFC wire values, bit positions and
// boundaries.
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
    codec::step_io pages{ .state_ = state, .input_ = std::span(wire).first(1), .output_ = {} };
    auto next = bits.read(pages, width, field::input);
    REQUIRE(next.has_value());
    if (width > raw::octet) {
      REQUIRE(!next.value_if()->has_value());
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
  codec::step_io pages{ .state_ = state, .input_ = std::span(wire).first(1), .output_ = {} };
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
  CHECK(*raw::length_ranges.expand({ 285, 0 }, field::match_length, 0).value_if() == 258);
  CHECK(!raw::length_ranges.expand({ 284, 31 }, field::match_length, 0).has_value());
  CHECK(!raw::length_ranges.lookup(286, field::match_length, 0).has_value());
  CHECK(!raw::distance_ranges.lookup(30, field::match_distance, 0).has_value());
  lz::inflate_window window;
  CHECK(!window.valid(1, 3, 3));
  constexpr auto value = std::byte{ 1 };
  window.push(value);
  CHECK(!window.valid(0, 3, 3));
  CHECK(!window.valid(2, 3, 3));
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
  CHECK(!window.valid(1, 3, 3));
}

TEST_CASE("Strict DEFLATE tables reject incomplete and reserved branches", "[stream-decoder]")
{
  using raw::alphabet;
  raw::decode_table table;
  constexpr std::array over{ 1U, 1U, 1U };
  constexpr std::array incomplete{ 2U, 2U };
  constexpr std::array singleton{ 1U };
  CHECK(!table.build(alphabet::distance, over).has_value());
  CHECK(!table.build(alphabet::distance, incomplete).has_value());
  CHECK(!table.build(alphabet::literal_length, singleton).has_value());
  CHECK(!table.build(alphabet::code_length, singleton).has_value());
  REQUIRE(table.build(alphabet::distance, {}).has_value());
  raw::codeword prefix;
  CHECK(!table.extend(prefix, 0).has_value());
  REQUIRE(table.build(alphabet::distance, singleton).has_value());
  auto const first = table.extend(prefix, 0);
  REQUIRE(first.has_value());
  CHECK(*first.value_if() == 0);
  CHECK(!table.extend(prefix, 1).has_value());
  static_assert(!raw::fixed_literal_table.empty() && !raw::fixed_distance_table.empty());
}

namespace {
struct drain_options
{
  std::size_t cap_ = 512;
  std::size_t page_ = 512;
};

struct driver
{
  raw::payload payload_;
  raw::unchecked_stream checksum_;
  codec::session state_;
  std::array<std::byte, 512> plain_{};

  auto run(std::span<unsigned char const> input, std::size_t split, drain_options options = {}) -> codec::step_result
  {
    state_.reset();
    payload_.reset(options.cap_);
    auto bytes = std::as_bytes(input);
    auto next = bytes.first(split);
    bool final = split == input.size();
    for (unsigned call = 0; call < 16384; ++call) {
      auto const offset = static_cast<std::size_t>(state_.progress_.delivered_bytes_);
      auto output = std::span(plain_).subspan(offset);
      REQUIRE(state_.begin(next.size(), final, 1).has_value());
      codec::step_io pages{
        .state_ = state_, .input_ = next, .output_ = output.first(std::min(options.page_, output.size()))
      };
      dacoexec::work_quota work = 1;
      auto const step = payload_.run(pages, work, checksum_);
      CHECK(work == 0);
      if (!step.has_value() || *step.value_if() == dacoexec::step_status::done) { return step; }
      next = pages.input_;
      if (*step.value_if() == dacoexec::step_status::need_input) {
        REQUIRE(!final);
        REQUIRE(next.empty());
        next = bytes.subspan(split);
        final = true;
      }
    }
    FAIL("No bounded DEFLATE completion");
  }
};
}// namespace

TEST_CASE("Stored and fixed DEFLATE blocks share history at unaligned boundaries", "[stream-decoder]")
{
  driver stream;
  constexpr std::array<unsigned char, 11> linked{ 0, 3, 0, 252, 255, 'a', 'b', 'c', 131, 32, 0 };
  constexpr std::array<unsigned char, 5> fixed{ 0x72, 4, 0x0c, 8, 0 };
  for (auto wire : { std::span<unsigned char const>{ linked }, std::span<unsigned char const>{ fixed } }) {
    for (std::size_t split = 0; split <= wire.size(); ++split) {
      REQUIRE(stream.run(wire, split).has_value());
      CHECK(stream.state_.progress_.blocks_ == 2);
      CHECK(stream.state_.progress_.input_bytes_ == wire.size());
      CHECK(stream.state_.progress_.delivered_bytes_ == (wire.size() == linked.size() ? 9U : 4U));
    }
  }
  constexpr std::array<unsigned char, 5> empty{ 1, 0, 0, 255, 255 };
  constexpr std::array<unsigned char, 5> bad{ 1, 0, 0, 255, 0 };
  CHECK(stream.run(empty, 1, { .cap_ = 0 }).has_value());
  CHECK(stream.run(bad, 1).error_if()->field_ == field::stored_complement);
  constexpr std::array<unsigned char, 1> reserved{ 7 };
  CHECK(*stream.run(reserved, 1).error_if() == failure{ errc::invalid_payload, field::block_type, 1 });
  CHECK(stream.run(linked, 1, { .cap_ = 2 }).error_if()->code_ == errc::output_limit_exceeded);
  CHECK(stream.state_.progress_.decoded_bytes_ == 0);
}

TEST_CASE("Dynamic headers carry repeats across alphabets and page splits", "[stream-decoder]")
{
  driver stream;
  using bytes = std::vector<unsigned char>;
  for (auto const &input : std::vector<bytes>{ { 5, 192, 181, 9, 0, 0, 0, 0, 160, 255, 191, 22 },
         { 5, 192, 181, 9, 0, 0, 0, 0, 160, 219, 252, 255, 41, 17 },
         { 13, 193, 181, 9, 0, 0, 0, 0, 160, 255, 191, 54, 0 },
         { 5, 194, 181, 9, 0, 0, 0, 0, 160, 255, 191, 118, 0 },
         { 5, 195, 181, 9, 0, 0, 0, 0, 160, 255, 191, 150, 0 },
         { 5, 223, 181, 9, 0, 0, 0, 0, 160, 255, 191, 246, 21 } }) {
    for (std::size_t split = 0; split <= input.size(); ++split) {
      REQUIRE(stream.run(input, split).has_value());
      CHECK(stream.state_.progress_.input_bytes_ == input.size());
      if (stream.state_.progress_.delivered_bytes_ != 0) { CHECK(stream.plain_.front() == std::byte{ 'A' }); }
    }
  }
  for (auto const &input : std::vector<bytes>{ { 245 },
         { 253 },
         { 5, 0, 0, 0 },
         { 5, 192, 181, 9, 0, 0, 0, 0, 160, 0 },
         { 5, 194, 181, 9, 0, 0, 0, 0, 160, 255, 191, 150, 0 },
         { 5, 194, 181, 9, 0, 0, 0, 0, 160, 255, 191, 118, 1 },
         { 5, 192, 181, 9, 0, 0, 0, 0, 160, 255, 239, 6 },
         { 5, 192, 181, 9, 0, 0, 0, 0, 160, 255, 223, 6 },
         { 13, 192, 181, 9, 0, 0, 0, 0, 160, 255, 175, 86, 1 },
         { 13, 192, 181, 9, 0, 0, 0, 0, 160, 255, 191, 86, 2 } }) {
    for (std::size_t split = 0; split <= input.size(); ++split) {
      auto const status = stream.run(input, split);
      REQUIRE(status.error_if());
      CHECK(status.error_if()->code_ == errc::invalid_payload);
      CHECK(status.error_if()->has_offset_);
    }
  }
}

TEST_CASE("A 258-byte match reserves once, then drains over one-byte output pages", "[stream-decoder]")
{
  // Fixed block. 'A' starts at bit 3, symbol 285 at 11, distance one
  // at 19, end-of-block at 24 and the aligned stream ends at 32.
  constexpr std::array<unsigned char, 4> wire{ 0x73, 0x1c, 5, 0 };
  driver stream;
  for (std::size_t split = 0; split <= wire.size(); ++split) {
    REQUIRE(stream.run(wire, split, { .cap_ = 259, .page_ = 1 }).has_value());
    auto const progress = stream.state_.progress_;
    CHECK(progress.reserved_bytes_ == 259);
    CHECK(progress.decoded_bytes_ == 259);
    CHECK(progress.delivered_bytes_ == 259);
    CHECK(progress.verified_bytes_ == 0);
    CHECK(progress.bit_offset_ == 32);
    CHECK(std::ranges::count(stream.plain_, std::byte{ 'A' }) == 259);
    auto const limited = stream.run(wire, split, { .cap_ = 258, .page_ = 1 });
    REQUIRE(limited.error_if());
    CHECK(*limited.error_if() == failure{ errc::output_limit_exceeded, field::match_length, 11 });
    CHECK(stream.state_.progress_.reserved_bytes_ == 1);
    CHECK(stream.state_.progress_.delivered_bytes_ == 1);
  }
  stream.state_.reset();
  stream.payload_.reset(259);
  auto bytes = std::as_bytes(std::span(wire)).subspan(0);
  for (unsigned call = 0; call < 9; ++call) {
    REQUIRE(stream.state_.begin(bytes.size(), true, 1).has_value());
    codec::step_io pages{ .state_ = stream.state_, .input_ = bytes, .output_ = {} };
    dacoexec::work_quota work = 1;
    auto const step = stream.payload_.run(pages, work, stream.checksum_);
    REQUIRE(step.value_if());
    CHECK(*step.value_if() == dacoexec::step_status::yielded);
    CHECK(stream.state_.progress_.bit_offset_ == 3 + call);
    bytes = pages.input_;
  }
  CHECK(stream.state_.progress_.decoded_bytes_ == 1);
  CHECK(stream.state_.progress_.delivered_bytes_ == 0);
}

TEST_CASE("Only raw DEFLATE requires EOF after payload alignment", "[stream-decoder]")
{
  constexpr std::array<unsigned char, 3> wire{ 3, 252, 0xa5 };
  driver wrapped;
  REQUIRE(wrapped.run(wire, wire.size()).has_value());
  CHECK(wrapped.state_.progress_.input_bytes_ == 2);
  CHECK(wrapped.state_.progress_.bit_offset_ == 16);
  raw::stream_decoder<raw::raw_stream> decoder;
  auto const input = std::as_bytes(std::span(wire));
  REQUIRE(decoder.reset().has_value());
  CHECK(*decoder.step(input, true, {}, 32).error_if() == failure{ errc::invalid_payload, field::end_of_stream, 16 });
  CHECK(decoder.progress().input_bytes_ == 2);
  REQUIRE(decoder.reset().has_value());
  CHECK(*decoder.step(input.first(2), false, {}, 32).value_if() == dacoexec::step_status::need_input);
  CHECK(!decoder.progress().complete_);
  CHECK(*decoder.step({}, true, {}, 1).value_if() == dacoexec::step_status::done);
  CHECK(decoder.progress().complete_);
  CHECK(decoder.progress().verified_bytes_ == 0);
}

namespace {
template<class Decoder> void exercise_splits(std::vector<unsigned char> input, std::size_t count)
{
  constexpr std::uint32_t seed = 1951;
  auto const wire = std::as_bytes(std::span(input));
  auto const check = [&](auto bytes, std::size_t cap) -> void {
    for (std::size_t split = 0; split <= bytes.size(); ++split) {
      CAPTURE(split, cap, bytes.size());
      REQUIRE(dacoexec::test::compare_stream<Decoder>(bytes, seed, split, cap));
    }
  };
  check(wire, 0);
  if (count != 0) { check(wire, count - 1); }
  for (std::size_t size = 0; size <= wire.size(); ++size) { check(wire.first(size), count); }
  for (auto &byte : input) {
    for (unsigned bit = 0; bit < raw::octet; ++bit) {
      auto const mask = static_cast<unsigned char>(1U << bit);
      byte ^= mask;
      check(wire, count);
      byte ^= mask;
    }
  }
}
}// namespace

TEST_CASE("Raw DEFLATE damage and limits are independent of page boundaries", "[stream-decoder]")
{
  using decoder = dacoexec::deflate::decoder;
  exercise_splits<decoder>({ 3, 0xfc }, 0);
  exercise_splits<decoder>({ 1, 1, 0, 0xfe, 0xff, 'A' }, 1);
  exercise_splits<decoder>({ 0x73, 0x1c, 5, 0 }, 259);
  exercise_splits<decoder>({ 5, 0xc0, 0xb5, 9, 0, 0, 0, 0, 0xa0, 0xdb, 0xfc, 0xff, 0x29, 0x11 }, 1);
}

TEST_CASE("Dynamic zero runs can span the last literal and first distance widths", "[stream-decoder]")
{
  driver stream;
  using bytes = std::vector<unsigned char>;
  for (auto const &input : std::vector<bytes>{ // Repeat 17 starts at index 257 and crosses the boundary at 258.
         { 13, 193, 181, 9, 0, 0, 0, 0, 160, 255, 191, 118, 0 },
         // Repeat 18 starts at index 257 and crosses the boundary at 259.
         { 21, 221, 181, 9, 0, 0, 0, 0, 160, 255, 191, 246, 21 },
         // All 286 literal/length positions, including the final unused widths.
         { 237, 192, 181, 9, 0, 0, 0, 0, 160, 255, 191, 246, 18, 1 } }) {
    CAPTURE(input);
    for (std::size_t split = 0; split <= input.size(); ++split) {
      CAPTURE(split);
      REQUIRE(stream.run(input, split, { .cap_ = 0 }).has_value());
      auto const &progress = stream.state_.progress_;
      CHECK(progress.input_bytes_ == input.size());
      CHECK(progress.bit_offset_ == input.size() * raw::octet);
      CHECK(progress.blocks_ == 1);
      CHECK(progress.delivered_bytes_ == 0);
    }
    exercise_splits<dacoexec::deflate::decoder>(input, 0);
  }
}

namespace {
using zlib_reader = raw::stream_decoder<dacoexec::detail::zlib::input_stream>;
}// namespace

TEST_CASE("Split RFC 1950 headers own exactly two bytes and constrain match history", "[stream-decoder]")
{
  using dacoexec::step_status;
  zlib_reader decoder;
  auto const reject = [&](unsigned char method, unsigned char flags, failure expected) -> void {
    std::array<unsigned char, 6> const data{ method, flags, 1, 2, 3, 4 };
    auto const wire = std::as_bytes(std::span(data));
    REQUIRE(decoder.reset().has_value());
    auto const head = decoder.step(wire.first(1), false, {}, 2);
    REQUIRE(head.has_value());
    REQUIRE(*head.value_if() == step_status::need_input);
    auto const result = decoder.step(wire.subspan(1), true, {}, 1);
    REQUIRE(!result.has_value());
    CHECK(*result.error_if() == expected);
    CHECK(decoder.progress().input_bytes_ == 2);
  };
  reject(0x78, 0x9d, { errc::invalid_archive, field::flags, 8 });
  reject(0x88, 0x1c, { errc::invalid_archive, field::window, 4 });
  reject(0x77, 9, { errc::unsupported_coder, field::method, 0 });
  reject(0x78, 0x20, { errc::unsupported_coder, field::dictionary, 13 });
  // 257 stored zeros then a fixed length 3, distance 257.
  std::vector<unsigned char> data{ 8, 0x1d, 0, 1, 1, 0xfe, 0xfe };
  data.insert(data.end(), 257, 0);
  data.insert(data.end(), { 3, 6, 0, 0, 1, 4, 0, 1 });
  std::array<std::byte, 260> output{};
  auto const read = [&]() -> codec::step_result {
    REQUIRE(decoder.reset().has_value());
    return decoder.step(std::as_bytes(std::span(data)), true, output, 256);
  };
  auto const narrow = read();
  REQUIRE(!narrow.has_value());
  CHECK(narrow.error_if()->field_ == field::match_distance);
  CHECK(decoder.progress().written_ == 257);
  data.front() = 0x18;
  data.at(1) = 0x19;
  REQUIRE(read().has_value());
  CHECK(decoder.progress().written_ == output.size());
}

TEST_CASE("RFC 1950 verifies the aligned Adler trailer and exact EOF together", "[stream-decoder]")
{
  using dacoexec::step_status;
  std::vector<unsigned char> data{
    0x78, 0x9c, 0x0b, 0xcf, 0xcc, 0xce, 0x2c, 0x48, 0x4d, 0xc9, 0x4c, 4, 0, 0x11, 0xe6, 3, 0x98
  };
  constexpr std::array expected{ 'W', 'i', 'k', 'i', 'p', 'e', 'd', 'i', 'a' };
  auto const wire = std::as_bytes(std::span(data));
  zlib_reader decoder;
  std::array<std::byte, expected.size()> output{};
  constexpr dacoexec::work_quota plenty = 256;
  REQUIRE(decoder.reset().has_value());
  auto const provisional = decoder.step(wire, false, output, plenty);
  REQUIRE(provisional.has_value());
  REQUIRE(*provisional.value_if() == step_status::need_input);
  CHECK(decoder.progress().delivered_bytes_ == expected.size());
  CHECK(decoder.progress().verified_bytes_ == 0);
  CHECK(std::ranges::equal(output, std::as_bytes(std::span(expected))));
  auto const eof = decoder.step({}, true, {}, 1);
  REQUIRE(eof.has_value());
  CHECK(*eof.value_if() == step_status::done);
  CHECK(decoder.progress().verified_bytes_ == expected.size());
  REQUIRE(decoder.reset().has_value());
  REQUIRE(decoder.step(wire, false, output, plenty).has_value());
  auto const twice = decoder.step(wire, true, {}, 1);
  REQUIRE(!twice.has_value());
  CHECK(*twice.error_if() == failure{ errc::invalid_payload, field::end_of_stream, wire.size() * raw::octet });
  CHECK(decoder.progress().verified_bytes_ == 0);
  exercise_splits<zlib_reader>(data, expected.size());
  exercise_splits<zlib_reader>({ 0x78, 0x9c, 3, 0, 0, 0, 0, 1 }, 0);
  data.back() ^= 1U;
  REQUIRE(decoder.reset().has_value());
  auto const corrupt = decoder.step(wire, true, output, plenty);
  REQUIRE(!corrupt.has_value());
  CHECK(*corrupt.error_if() == failure{ errc::checksum_mismatch, field::checksum, 13 * raw::octet });
  CHECK(decoder.progress().verified_bytes_ == 0);
}

TEST_CASE("RFC 1952 header transitions discard bounded metadata even across one-byte pages", "[stream-decoder]")
{
  using dacoexec::step_status;
  using reader = dacoexec::detail::gzip::header_reader;
  auto const scan =
    [](unsigned char flags, std::vector<unsigned char> extra, unsigned char method = 8) -> codec::step_result {
    std::vector<unsigned char> bytes{ 0x1f, 0x8b, method, flags, 0, 0, 0, 0, 0, 0xff };
    bytes.insert(bytes.end(), extra.begin(), extra.end());
    auto const wire = std::as_bytes(std::span(bytes));
    codec::session state;
    state.reset();
    reader header;
    for (std::size_t offset = 0; offset < wire.size(); ++offset) {
      REQUIRE(state.begin(1, false, 1).has_value());
      codec::step_io pages{ .state_ = state, .input_ = wire.subspan(offset, 1), .output_ = {} };
      auto const status = header.advance(pages);
      REQUIRE(pages.input_.empty());
      if (!status.has_value() || *status.value_if() == step_status::done) {
        if (status.has_value()) { CHECK(offset + 1 == wire.size()); }
        return status;
      }
    }
    REQUIRE(state.begin(0, true, 1).has_value());
    codec::step_io pages{ .state_ = state, .input_ = {}, .output_ = {} };
    return header.advance(pages);
  };
  auto const valid = [](auto result) -> void {
    REQUIRE(result.has_value());
    CHECK(*result.value_if() == step_status::done);
  };
  auto const reject = [](auto result, failure expected) -> void {
    REQUIRE(!result.has_value());
    CHECK(*result.error_if() == expected);
  };
  valid(scan(0, {}));
  valid(scan(2, { 0x90, 0xc9 }));
  valid(scan(4, { 0, 0 }));
  valid(scan(4, { 3, 0, 'a', 0, 'b' }));
  valid(scan(8, { 'a', 0 }));
  valid(scan(16, { 'b', 0 }));
  valid(scan(14, { 3, 0, 'A', 'B', 'C', 'D', 0, 0xf7, 0x40 }));
  std::vector<unsigned char> name(8192, 'x');
  name.push_back(0);
  valid(scan(8, name));
  reject(scan(0, {}, 9), { errc::unsupported_coder, field::method, 16 });
  reject(scan(32, {}), { errc::invalid_archive, field::flags, 24 });
  reject(scan(2, { 0x91, 0xc9 }), { errc::checksum_mismatch, field::header_checksum, 80 });
  reject(scan(8, { 'x' }), { errc::truncated_input, field::name, 88 });
  reject(scan(16, { 'x' }), { errc::truncated_input, field::comment, 88 });
}

TEST_CASE("Gzip verifies complete members and preserves their prefix on later damage", "[stream-decoder]")
{
  using decoder = raw::stream_decoder<dacoexec::detail::gzip::input_stream>;
  using dacoexec::step_status;
  std::vector<unsigned char> const member{
    0x1f, 0x8b, 8, 0, 0, 0, 0, 0, 0, 0xff, 0x73, 4, 0, 0x8b, 0x9e, 0xd9, 0xd3, 1, 0, 0, 0
  };
  std::vector<unsigned char> const empty{ 0x1f, 0x8b, 8, 0, 0, 0, 0, 0, 0, 0xff, 3, 0, 0, 0, 0, 0, 0, 0, 0, 0 };
  auto pair = member;
  pair.insert(pair.end(), member.begin(), member.end());
  exercise_splits<decoder>(empty, 0);
  exercise_splits<decoder>(pair, 2);
  decoder stream;
  auto const wire = std::as_bytes(std::span(pair));
  std::array<std::byte, 2> output{};
  constexpr dacoexec::work_quota enough = 512;
  REQUIRE(stream.reset().has_value());
  auto const prefix = stream.step(wire.first(member.size()), false, output, enough);
  REQUIRE(prefix.has_value());
  CHECK(*prefix.value_if() == step_status::need_input);
  CHECK(stream.progress().members_ == 1);
  CHECK(stream.progress().verified_bytes_ == 1);
  CHECK(!stream.progress().complete_);
  auto const trailing = stream.step(wire.first(1), true, {}, enough);
  REQUIRE(!trailing.has_value());
  CHECK(*trailing.error_if() == failure{ errc::truncated_input, field::signature, (member.size() + 1) * raw::octet });
  auto const reject = [&](auto input, failure expected) -> void {
    REQUIRE(stream.reset().has_value());
    auto const status = stream.step(input, true, output, enough);
    REQUIRE(!status.has_value());
    CHECK(*status.error_if() == expected);
    CHECK(stream.progress().members_ == 1);
    CHECK(stream.progress().verified_bytes_ == 1);
    CHECK(!stream.progress().complete_);
  };
  pair.back() ^= 1U;
  reject(wire, { errc::invalid_payload, field::member_size, (wire.size() - 4) * raw::octet });
  pair.at(pair.size() - 8) ^= 1U;
  reject(wire, { errc::checksum_mismatch, field::checksum, (wire.size() - 8) * raw::octet });
  reject(wire.first(wire.size() - 1), { errc::truncated_input, field::member_size, (wire.size() - 1) * raw::octet });
  pair.at(member.size()) = 0;
  reject(wire, { errc::invalid_payload, field::signature, member.size() * raw::octet });
}

TEST_CASE("Gzip preserves absolute coordinates beyond 32-bit and floating point integer precision", "[stream-decoder]")
{
  using input_stream = dacoexec::detail::gzip::input_stream;
  constexpr std::array<unsigned char, 21> member{
    0x1f, 0x8b, 8, 0, 0, 0, 0, 0, 0, 0xff, 0x73, 4, 0, 0x8b, 0x9e, 0xd9, 0xd3, 1, 0, 0, 0
  };
  for (unsigned const shift : { 32U, 53U }) {
    constexpr dacoexec::work_quota plenty = 512;
    auto const previous = (std::uint64_t{ 1 } << shift) + 1;
    codec::session state;
    state.reset();
    auto &progress = state.progress_;
    progress.decoded_bytes_ = previous;
    progress.delivered_bytes_ = previous;
    progress.verified_bytes_ = previous;
    progress.reserved_bytes_ = previous;
    progress.input_bytes_ = previous;
    progress.bit_offset_ = previous * raw::octet;
    progress.members_ = previous;
    auto wire = member;
    std::array<std::byte, 1> output{};
    input_stream stream;
    stream.reset(previous + 1);
    REQUIRE(state.begin(wire.size(), false, plenty).has_value());
    codec::step_io pages{ .state_ = state, .input_ = std::as_bytes(std::span(wire)), .output_ = output };
    auto const prefix = stream.run(pages, plenty);
    REQUIRE(prefix.has_value());
    CHECK(*prefix.value_if() == dacoexec::step_status::need_input);
    CHECK(progress.members_ == previous + 1);
    CHECK(progress.verified_bytes_ == previous + 1);
    CHECK(progress.input_bytes_ == previous + wire.size());
    CHECK(progress.bit_offset_ == (previous + wire.size()) * raw::octet);
    wire.front() = 0;
    pages.input_ = std::as_bytes(std::span(wire));
    REQUIRE(state.begin(wire.size(), true, plenty).has_value());
    auto const bad = stream.run(pages, plenty);
    REQUIRE(!bad.has_value());
    CHECK(*bad.error_if() == failure{ errc::invalid_payload, field::signature, (previous + wire.size()) * raw::octet });
    CHECK(progress.verified_bytes_ == previous + 1);
  }
}

// NOLINTEND(cppcoreguidelines-avoid-magic-numbers,readability-magic-numbers)
