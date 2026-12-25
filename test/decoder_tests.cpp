#include "support/host_io.hpp"
#include <array>
#include <catch2/catch_test_macros.hpp>
#include <cstddef>
#include <dacoexec/decoder.hpp>
#include <dacoexec/detail/codec/count.hpp>
#include <dacoexec/detail/codec/native_fields.hpp>
#include <dacoexec/detail/codec/step.hpp>
#include <dacoexec/detail/rle/frame.hpp>
#include <dacoexec/detail/rle/packet_reader.hpp>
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

TEST_CASE("A step cursor owns no pages across calls and drains a prefix exactly once", "[decoder]")
{
  using namespace dacoexec::detail::codec;
  session state;
  state.reset();
  std::array<std::byte, 2> buffer{ std::byte{ 1 }, std::byte{ 2 } };
  std::array<std::byte, 2> output{};
  REQUIRE(state.begin(0, false, 1).has_value());
  step_io empty{ state, {}, {} };
  CHECK(*empty.missing(errc::truncated_input, field::input).value_if() == step_status::need_input);
  CHECK(*empty.drain(buffer).value_if() == 0);
  for (std::size_t i = 0; i != buffer.size(); ++i) {
    auto const page = std::span(buffer).subspan(i, 1);
    REQUIRE(state.begin(1, i == 1, 1).has_value());
    step_io io{ state, page, std::span(output).subspan(i, 1) };
    REQUIRE(io.consume(1).has_value());
    CHECK(io.input_.empty());
    CHECK(*io.drain(page).value_if() == 1);
    REQUIRE(state.finish(step_result::success(step_status::yielded)).has_value());
  }
  CHECK(output == buffer);
  CHECK(state.progress_.bit_offset_ == 16);
  CHECK(state.progress_.delivered_bytes_ == 2);
  REQUIRE(state.begin(0, true, 1).has_value());
  CHECK(empty.missing(errc::truncated_input, field::input).error_if()->bit_offset_ == 16);
  CHECK(*state.cancel().value_if() == step_status::cancelled);
  CHECK(state.begin(0, true, 1).error_if()->code_ == errc::invalid_state);
  CHECK(state.progress_.consumed_ == 0);
  state.reset();
  CHECK(state.progress_.delivered_bytes_ == 0);
  CHECK(state.begin(0, false, 0).error_if()->code_ == errc::invalid_argument);
  state.reset();
  REQUIRE(state.begin(1, true, 1).has_value());
  CHECK(state.begin(1, false, 1).error_if()->code_ == errc::invalid_argument);
}

TEST_CASE("Native fields enforce tag policy, size and output budget before bodies", "[decoder]")
{
  using namespace dacoexec::detail::codec;
  constexpr auto signature = native_magic<std::array{ 'D', 'R', 'L', '1' }>;
  auto bytes = signature;
  CHECK(check_signature(bytes, signature).has_value());
  for (auto &byte : bytes) {
    byte ^= std::byte{ 1 };
    CHECK_FALSE(check_signature(bytes, signature).has_value());
    byte ^= std::byte{ 1 };
  }
  auto frame = encode_frame_header(native_header{ native_kind::alternate, 4, 2, 0 });
  CHECK(checked_native_header<true>(frame, { 4 }).has_value());
  CHECK(checked_native_header<false>(frame, { 4 }).error_if()->field_ == field::frame_tag);
  frame.front() = std::byte{ 0 };
  CHECK_FALSE(checked_native_header<false>(frame, { 4 }).has_value());
  frame.front() = std::byte{ 1 };
  CHECK(checked_native_header<false>(frame, { 4, 4 }).has_value());
  CHECK(checked_native_header<false>(frame, { 4, 3 }).error_if()->code_ == errc::output_limit_exceeded);
  CHECK(checked_native_header<false>(frame, { 3 }).error_if()->field_ == field::plain_size);
  frame.at(size_field_offset) = std::byte{ 1 };
  CHECK(checked_native_header<false>(frame, { 1 }).error_if()->field_ == field::payload_size);
  for (auto offset : { size_field_offset, payload_field_offset, crc_field_offset }) {
    frame = encode_frame_header(native_header{});
    CHECK(checked_native_header<false>(frame, { 1, 0 }).has_value());
    frame.at(offset) = std::byte{ 1 };
    CHECK_FALSE(checked_native_header<false>(frame, { 1 }).has_value());
  }
}

TEST_CASE("Packet controls respect the declared body and carry split literals", "[decoder]")
{
  using namespace dacoexec::detail::rle;
  packet_reader packet;
  std::array<std::byte, max_run> output{};
  constexpr std::array value{ std::byte{ 'X' } };
  for (auto control : { 0U, 127U, 128U, 255U }) {
    auto const count = control < max_literals ? control + 1 : control - run_bias;
    auto const body = control < max_literals ? count : 1;
    auto const tag = static_cast<std::byte>(control);
    CHECK_FALSE(packet.start(tag, body - 1, count).has_value());
    CHECK_FALSE(packet.start(tag, body, count - 1).has_value());
    REQUIRE(packet.start(tag, body, count).has_value());
    CHECK(packet.required(0) == 0);
    std::size_t written = 0;
    for (std::size_t i = 0; i < body; ++i) {
      CHECK(packet.required(1) == 1);
      written += packet.expand(value, std::span(output).subspan(written));
    }
    CHECK(packet.pending_ == 0);
    CHECK(written == count);
    CHECK(std::ranges::count(output, value.front()) >= static_cast<std::ptrdiff_t>(count));
  }
}

TEST_CASE("One-byte frame fragments never consume a following frame or publish before CRC", "[decoder]")
{
  using namespace dacoexec::detail::codec;
  using dacoexec::detail::rle::frame;
  constexpr std::array repeat{ std::byte{ 129 }, std::byte{ 'A' } };
  constexpr std::array raw{ std::byte{ 'A' }, std::byte{ 'A' }, std::byte{ 'A' }, std::byte{ 'A' } };
  std::array<std::byte, 4> scratch{};
  for (auto kind : { native_kind::raw, native_kind::compressed }) {
    auto const body = kind == native_kind::raw ? std::span<std::byte const>(raw) : std::span<std::byte const>(repeat);
    for (auto checksum : { 0U, 0x9b0d08f1U }) {
      frame current{ { kind, 4, static_cast<std::uint32_t>(body.size()), checksum }, 168 };
      session state;
      state.reset();
      for (auto const &value : body) {
        REQUIRE(state.begin(1, false, 1).has_value());
        step_io io{ state, { &value, 1 }, {} };
        REQUIRE(current.expand(io, scratch).has_value());
        CHECK(state.progress_.written_ == 0);
      }
      CHECK(scratch == raw);
      CHECK(current.left_ == 0);
      auto const verified = current.verify(scratch);
      CHECK(verified.has_value() == (checksum != 0));
      if (checksum == 0) { CHECK(verified.error_if()->bit_offset_ == 136); }
    }
  }
  session state;
  state.reset();
  REQUIRE(state.begin(2, true, 1).has_value());
  step_io io{ state, repeat, {} };
  frame current{ { native_kind::compressed, 4, 1, 0 }, 168 };
  CHECK(current.expand(io, scratch).error_if()->code_ == errc::invalid_payload);
  CHECK(io.input_.size() == 1);
}
