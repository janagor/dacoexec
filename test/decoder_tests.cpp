#include "support/host_io.hpp"
#include <algorithm>
#include <array>
#include <catch2/catch_test_macros.hpp>
#include <cstddef>
#include <cstdint>
#include <dacoexec/decoder.hpp>
#include <dacoexec/detail/codec/count.hpp>
#include <dacoexec/detail/codec/frame_decoder.hpp>
#include <dacoexec/detail/codec/frame_header.hpp>
#include <dacoexec/detail/codec/input_frame.hpp>
#include <dacoexec/detail/codec/native_decoder.hpp>
#include <dacoexec/detail/codec/native_fields.hpp>
#include <dacoexec/detail/codec/step.hpp>
#include <dacoexec/detail/rle/frame.hpp>
#include <dacoexec/detail/rle/packet_reader.hpp>
#include <dacoexec/detail/support/crc32.hpp>
#include <dacoexec/errc.hpp>
#include <dacoexec/result.hpp>
#include <dacoexec/rle.hpp>
#include <limits>
#include <span>
#include <string>
#include <type_traits>

TEST_CASE("A host read error and a partially accepted write stop delivery", "[decoder]")
{
  using dacoexec::test::page_source;
  using dacoexec::test::bounded_sink;
  constexpr std::array input{ std::byte{ 7 }, std::byte{ 8 } };
  std::array<std::byte, 2> page{};
  page_source source{ .remaining_ = input, .fail_ = true };
  CHECK(source.read(page) == input.size());
  CHECK(page == input);
  CHECK_THROWS_AS(source.read(page), page_source::read_failure);
  for (auto size : { 0U, 1U }) {
    bounded_sink sink{ .storage_ = std::span(page).first(size) };
    page_source reader{ .remaining_ = input };
    auto const encoded = dacoexec::rle::encode(reader, sink);
    REQUIRE(encoded.error_if());
    CHECK(encoded.error_if()->code_ == dacoexec::errc::io_error);
    CHECK(sink.accepted_ == size);
    CHECK(sink.calls_ == 1);
    if (size != 0) { CHECK(page.front() == std::byte{ 'D' }); }
  }
}

namespace {
using dacoexec::errc;
using dacoexec::field;
using dacoexec::failure;
using dacoexec::result;
using dacoexec::result_value;
using dacoexec::step_status;

constexpr auto result_contract() -> bool
{
  auto value = result<int>::success(3);
  if (!value.has_value() || *value.value_if() != 3 || value.error_if() != nullptr) { return false; }
  value = result<int>::fail({ errc::invalid_archive, field::signature, 0 });
  if (value.has_value() || value.value_if() != nullptr || !value.error_if()->has_offset_
      || value.error_if()->bit_offset_ != 0) {
    return false;
  }
  value = result<int>::success(4);
  auto empty = result<void>::success();
  if (!empty.has_value() || empty.error_if() != nullptr) { return false; }
  empty = result<void>::fail({ errc::invalid_state, field::session });
  return !empty.has_value() && !empty.error_if()->has_offset_ && *value.value_if() == 4;
}

static_assert(result_contract());
static_assert(!result_value<int &> && !result_value<std::string> && !result_value<failure>);
static_assert(!result_value<std::array<std::byte, dacoexec::max_result_size + 1>>);
static_assert(!std::is_default_constructible_v<failure>);
static_assert(std::is_trivially_copyable_v<result<int>> && std::is_trivially_copyable_v<result<void>>);
static_assert(std::is_nothrow_copy_assignable_v<result<int>> && std::is_nothrow_move_constructible_v<result<int>>);
static_assert(noexcept(result<int>::success(1).value_if()) && noexcept(result<void>::success().error_if()));
}// namespace

TEST_CASE("Checked counts preserve their previous value on overflow", "[decoder]")
{
  namespace codec = dacoexec::detail::codec;
  constexpr auto maximum = std::numeric_limits<std::uint64_t>::max();
  std::uint64_t total = 0;
  CHECK(codec::advance_count(total, 0, field::input).has_value());
  CHECK(codec::advance_count(total, maximum, field::input).has_value());
  auto overflow = codec::advance_count(total, 1, field::input);
  REQUIRE(overflow.error_if());
  CHECK(overflow.error_if()->code_ == errc::numeric_overflow);
  CHECK(total == maximum);
  constexpr auto byte_bits = 8U;
  total -= byte_bits;
  CHECK(codec::advance_bytes_as_bits(total, 1).has_value());
  CHECK_FALSE(codec::advance_bytes_as_bits(total, 1).has_value());
  CHECK(total == maximum);
  total = 0;
  CHECK_FALSE(codec::advance_bytes_as_bits(total, (maximum / byte_bits) + 1).has_value());
  CHECK(total == 0);
}

TEST_CASE("A step cursor owns no pages across calls and drains a prefix exactly once", "[decoder]")
{
  namespace codec = dacoexec::detail::codec;
  codec::session state;
  state.reset();
  std::array<std::byte, 2> buffer{ std::byte{ 1 }, std::byte{ 2 } };
  std::array<std::byte, 2> output{};
  REQUIRE(state.begin(0, false, 1).has_value());
  codec::step_io empty{ .state_ = state, .input_ = {}, .output_ = {} };
  CHECK(*empty.missing(errc::truncated_input, field::input).value_if() == step_status::need_input);
  CHECK(*empty.drain(buffer).value_if() == 0);
  for (std::size_t i = 0; i != buffer.size(); ++i) {
    auto const page = std::span(buffer).subspan(i, 1);
    REQUIRE(state.begin(1, i == 1, 1).has_value());
    codec::step_io pages{ .state_ = state, .input_ = page, .output_ = std::span(output).subspan(i, 1) };
    REQUIRE(pages.consume(1).has_value());
    CHECK(pages.input_.empty());
    CHECK(*pages.drain(page).value_if() == 1);
    REQUIRE(state.finish(codec::step_result::success(step_status::yielded)).has_value());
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
  namespace codec = dacoexec::detail::codec;
  constexpr auto signature = codec::native_magic<std::array{ 'D', 'R', 'L', '1' }>;
  auto bytes = signature;
  CHECK(codec::check_signature(bytes, signature).has_value());
  for (auto &byte : bytes) {
    byte ^= std::byte{ 1 };
    CHECK_FALSE(codec::check_signature(bytes, signature).has_value());
    byte ^= std::byte{ 1 };
  }
  auto frame = codec::encode_frame_header(
    codec::native_header{ .kind_ = codec::native_kind::alternate, .uncompressed_size_ = 4, .payload_size_ = 2 });
  CHECK(codec::checked_native_header<codec::two_profiles>(frame, { 4 }).has_value());
  CHECK(codec::checked_native_header(frame, { 4 }).error_if()->field_ == field::frame_tag);
  frame.front() = std::byte{ 0 };
  CHECK_FALSE(codec::checked_native_header(frame, { 4 }).has_value());
  frame.front() = std::byte{ 1 };
  CHECK(codec::checked_native_header(frame, { 4, 4 }).has_value());
  CHECK(codec::checked_native_header(frame, { 4, 3 }).error_if()->code_ == errc::output_limit_exceeded);
  CHECK(codec::checked_native_header(frame, { 3 }).error_if()->field_ == field::plain_size);
  frame.at(codec::size_field_offset) = std::byte{ 1 };
  CHECK(codec::checked_native_header(frame, { 1 }).error_if()->field_ == field::payload_size);
  for (auto offset : { codec::size_field_offset, codec::payload_field_offset, codec::crc_field_offset }) {
    frame = codec::encode_frame_header(codec::native_header{});
    CHECK(codec::checked_native_header(frame, { 1, 0 }).has_value());
    frame.at(offset) = std::byte{ 1 };
    CHECK_FALSE(codec::checked_native_header(frame, { 1 }).has_value());
  }
}

TEST_CASE("Native frame profiles enforce tag-specific body lengths", "[decoder]")
{
  namespace codec = dacoexec::detail::codec;
  constexpr std::array arithmetic{ 5U, 5U, 4U, 4U };
  for (unsigned tag = 1; tag <= 4; ++tag) {
    for (unsigned count = 1; count <= 6; ++count) {
      auto const bytes = codec::encode_frame_header(codec::native_header{
        .kind_ = static_cast<codec::native_kind>(tag), .uncompressed_size_ = 1, .payload_size_ = count });
      auto const checked = codec::checked_native_header<arithmetic>(bytes, { 6 });
      REQUIRE(checked.has_value() == (count >= (tag <= 2 ? 5U : 4U)));
      if (auto const *error = checked.error_if()) {
        REQUIRE(*error == dacoexec::failure{ dacoexec::errc::invalid_frame, field::payload_size, 40 });
      }
    }
  }
  for (unsigned tag = 5; tag < 255; ++tag) {
    auto const bytes = codec::encode_frame_header(codec::native_header{
      .kind_ = static_cast<codec::native_kind>(tag), .uncompressed_size_ = 1, .payload_size_ = 6 });
    REQUIRE(codec::checked_native_header<arithmetic>(bytes, { 6 }).error_if()->field_ == field::frame_tag);
  }
}

TEST_CASE("Packet controls respect the declared body and carry split literals", "[decoder]")
{
  using dacoexec::detail::rle::packet_reader;
  using dacoexec::detail::rle::max_run;
  using dacoexec::detail::rle::max_literals;
  using dacoexec::detail::rle::run_bias;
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
  namespace codec = dacoexec::detail::codec;
  using dacoexec::detail::rle::frame;
  constexpr auto body_start = 168U;
  constexpr std::array repeat{ std::byte{ 129 }, std::byte{ 'A' } };
  constexpr std::array raw{ std::byte{ 'A' }, std::byte{ 'A' }, std::byte{ 'A' }, std::byte{ 'A' } };
  std::array<std::byte, 4> scratch{};
  for (auto kind : { codec::native_kind::raw, codec::native_kind::compressed }) {
    auto const body =
      kind == codec::native_kind::raw ? std::span<std::byte const>(raw) : std::span<std::byte const>(repeat);
    for (auto checksum : { 0U, 0x9b0d08f1U }) {
      frame current{ .header_ = { .kind_ = kind,
                       .uncompressed_size_ = 4,
                       .payload_size_ = static_cast<std::uint32_t>(body.size()),
                       .crc32_ = checksum },
        .body_start_ = body_start };
      codec::session state;
      state.reset();
      for (auto const &value : body) {
        REQUIRE(state.begin(1, false, 1).has_value());
        codec::step_io pages{ .state_ = state, .input_ = { &value, 1 }, .output_ = {} };
        REQUIRE(current.expand(pages, scratch).has_value());
        CHECK(state.progress_.written_ == 0);
      }
      CHECK(scratch == raw);
      CHECK(current.left_ == 0);
      auto const verified = current.verify(scratch);
      CHECK(verified.has_value() == (checksum != 0));
      if (checksum == 0) { CHECK(verified.error_if()->bit_offset_ == 136); }
    }
  }
  codec::session state;
  state.reset();
  REQUIRE(state.begin(2, true, 1).has_value());
  codec::step_io pages{ .state_ = state, .input_ = repeat, .output_ = {} };
  frame current{ .header_ = { .kind_ = codec::native_kind::compressed, .uncompressed_size_ = 4, .payload_size_ = 1 },
    .body_start_ = body_start };
  CHECK(current.expand(pages, scratch).error_if()->code_ == errc::invalid_payload);
  CHECK(pages.input_.size() == 1);
}

TEST_CASE("Only compressed data frames construct codec state", "[decoder]")
{
  namespace codec = dacoexec::detail::codec;
  using kind = codec::native_kind;

  struct counted_payload
  {
    static auto constructions() noexcept -> std::size_t &
    {
      static std::size_t count = 0;
      return count;
    }

    counted_payload() noexcept { ++constructions(); }

    counted_payload(counted_payload const &) = delete;
    auto operator=(counted_payload const &) -> counted_payload & = delete;
    counted_payload(counted_payload &&) = delete;
    auto operator=(counted_payload &&) -> counted_payload & = delete;
    ~counted_payload() = default;

    static auto missing_field() noexcept -> field { return field::body; }

    // One byte in, one byte out. The only behavior under test is the
    // lifetime of the noncopyable state in the shared frame driver.
    static auto expand(codec::input_frame<counted_payload> &frame,
      codec::step_io &pages,
      std::span<std::byte> scratch) noexcept -> result<void>
    {
      scratch.front() = pages.input_.front();
      ++frame.produced_;
      --frame.left_;
      return pages.consume(1);
    }
  };

  constexpr auto signature = codec::native_magic<std::array{ 'T', 'E', 'S', 'T' }>;
  constexpr std::array kinds{ kind::raw, kind::raw, kind::compressed, kind::raw, kind::alternate, kind::compressed };
  constexpr std::array body{ std::byte{ 'A' } };
  constexpr auto quota = 8U;
  std::array<std::byte, 1> scratch{};
  std::array<std::byte, 1> output{};
  counted_payload::constructions() = 0;
  codec::frame_decoder<codec::input_frame<counted_payload>, signature, codec::native_limits, codec::two_profiles>
    decoder;
  REQUIRE(decoder.reset({ .max_frame_size_ = 1, .max_output_bytes_ = kinds.size() }, scratch).has_value());
  auto const feed = [&](std::span<std::byte const> bytes) -> void {
    auto const step = decoder.step(bytes, false, output, quota);
    REQUIRE(step.value_if());
    REQUIRE(*step.value_if() == step_status::need_input);
    REQUIRE(decoder.progress().consumed_ == bytes.size());
  };
  feed(signature);
  CHECK(counted_payload::constructions() == 0);
  std::size_t expected = 0;
  for (auto tag : kinds) {
    feed(codec::encode_frame_header(codec::native_header{
      .kind_ = tag, .uncompressed_size_ = 1, .payload_size_ = 1, .crc32_ = dacoexec::detail::support::crc32(body) }));
    if (tag != kind::raw) { ++expected; }
    CHECK(counted_payload::constructions() == expected);
    feed(body);
    CHECK(counted_payload::constructions() == expected);
    CHECK(decoder.progress().written_ == body.size());
    CHECK(output == body);
  }
  auto const done = decoder.step(codec::encode_frame_header(codec::native_header{}), true, {}, quota);
  REQUIRE(done.value_if());
  CHECK(*done.value_if() == step_status::done);
  CHECK(decoder.progress().frames_ == kinds.size());
  CHECK(counted_payload::constructions() == expected);
}
