#include "../src/decoder_driver.hpp"
#include "archive_contract.hpp"
#include "error_test_utils.hpp"
#include "support/host_io.hpp"
#include "support/rle_schedules.hpp"
#include <algorithm>
#include <array>
#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers.hpp>
#include <cstddef>
#include <cstdint>
#include <dacoexec/decoder.hpp>
#include <dacoexec/detail/codec/frame_header.hpp>
#include <dacoexec/detail/codec/stream.hpp>
#include <dacoexec/detail/rle/archive_format.hpp>
#include <dacoexec/detail/rle/packets.hpp>
#include <dacoexec/errc.hpp>
#include <dacoexec/error.hpp>
#include <dacoexec/result.hpp>
#include <dacoexec/rle.hpp>
#include <dacoexec/rle_decoder.hpp>
#include <dacoexec/views.hpp>
#include <filesystem>
#include <fstream>
#include <ios>
#include <iterator>
#include <ranges>
#include <span>
#include <utility>
#include <vector>

namespace {
using dacoexec::errc;
using dacoexec::exception;
using dacoexec::failure;
using dacoexec::field;
using dacoexec::step_status;
namespace rle = dacoexec::rle;
namespace views = dacoexec::views;
namespace test = dacoexec::test;
namespace client = dacoexec::client;
using bytes = std::vector<std::byte>;
using dacoexec::detail::rle::decode_packets;
using dacoexec::detail::rle::encode_packets;
constexpr std::byte byte_a{ 0x41 };
constexpr std::byte byte_b{ 0x42 };

constexpr std::byte run_three{ 0x80 };
constexpr std::byte run_four{ 0x81 };
constexpr std::byte run_five{ 0x82 };
constexpr std::size_t max_repeat = 130;
constexpr std::size_t max_literal = 128;
constexpr unsigned run_bias = 125;

auto check_packets(bytes const &plain, bytes const &packets) -> void
{
  CHECK(encode_packets(plain) == packets);
  CHECK(decode_packets(packets, plain.size()) == plain);
}
}// namespace

TEST_CASE("RLE greedily splits repeats at 130 and reconsiders the tail", "[rle]")
{
  check_packets({}, {});
  check_packets({ byte_a }, { std::byte{ 0 }, byte_a });
  check_packets({ byte_a, byte_a }, { std::byte{ 1 }, byte_a, byte_a });
  check_packets({ byte_a, byte_a, byte_a }, { run_three, byte_a });
  check_packets({ byte_a, byte_a, byte_a, byte_a }, { run_four, byte_a });
  for (auto length : { 127U, 128U, 129U, 130U }) {
    check_packets(bytes(length, byte_a), { static_cast<std::byte>(length + run_bias), byte_a });
  }
  constexpr std::byte full{ 255 };
  check_packets(bytes(max_repeat + 1, byte_a), { full, byte_a, std::byte{ 0 }, byte_a });
  check_packets(bytes(2 * max_repeat, byte_a), { full, byte_a, full, byte_a });
  check_packets(bytes((2 * max_repeat) + 1, byte_a), { full, byte_a, full, byte_a, std::byte{ 0 }, byte_a });
  check_packets(bytes((2 * max_repeat) + 2, byte_a), { full, byte_a, full, byte_a, std::byte{ 1 }, byte_a, byte_a });
  check_packets({ byte_b, byte_a, byte_a, byte_a, byte_b, byte_b, byte_b, byte_a },
    { std::byte{ 0 }, byte_b, run_three, byte_a, run_three, byte_b, std::byte{ 0 }, byte_a });
}

TEST_CASE("RLE literals stop before a run or at 128 bytes", "[rle]")
{
  bytes plain;
  for (std::size_t index = 0; index < max_literal; ++index) { plain.push_back(static_cast<std::byte>(index)); }
  bytes packets{ std::byte{ max_literal - 1 } };
  packets.insert(packets.end(), plain.begin(), plain.end());
  check_packets(plain, packets);
  plain.push_back(byte_a);
  packets.insert(packets.end(), { std::byte{ 0 }, byte_a });
  check_packets(plain, packets);
  plain.insert(plain.end(), 3, byte_b);
  packets.insert(packets.end(), { run_three, byte_b });
  check_packets(plain, packets);
}

TEST_CASE("RLE rejects incomplete, extra and overlong packets", "[rle]")
{
  auto const rejects = [](bytes const &packets, std::size_t size) -> void {
    CHECK_THROWS_MATCHES(
      decode_packets(packets, size), dacoexec::exception, dacoexec::test::error_is(dacoexec::errc::invalid_payload));
  };
  rejects({ run_three }, 3);
  rejects({ std::byte{ 1 }, byte_a }, 2);
  rejects({ std::byte{ 0 }, byte_a, std::byte{ 0 }, byte_b }, 1);
  rejects({ run_three, byte_a }, 2);
  rejects({ std::byte{ 1 }, byte_a, byte_b }, 1);
  rejects({ std::byte{ 0 }, byte_a }, 2);
}

namespace {
auto fixture(char const *name) -> bytes
{
  std::ifstream file(std::filesystem::path(DACOEXEC_FIXTURE_DIR) / "rle" / name, std::ios::binary);
  REQUIRE(file.is_open());
  std::vector<char> const data{ std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>() };
  auto const view = std::as_bytes(std::span(data));
  return { view.begin(), view.end() };
}
}// namespace

TEST_CASE("DRL1 counts the complete body and uses RAW on a tie", "[rle][archive]")
{
  using format = dacoexec::detail::rle::stream_format;
  namespace codec = dacoexec::detail::codec;
  namespace contract = dacoexec::test::archive;
  auto const check_wire = [](bytes const &plain, bytes const &wire) -> void {
    contract::span_sink sink;
    auto const stats = codec::compress_stream<format>(plain, sink, {});
    CHECK(sink.data_ == wire);
    CHECK(stats.output_bytes_ == wire.size());
  };
  check_wire(bytes(4, byte_a), fixture("repeat.drl"));
  check_packets({ byte_a, byte_a, byte_a, byte_b }, { run_three, byte_a, std::byte{ 0 }, byte_b });
  check_wire({ byte_a, byte_a, byte_a, byte_b }, fixture("tie.drl"));

  // N = 1 and P = 2 is legal, but both must fit the configured frame limit.
  auto const expanded = fixture("expanded.drl");
  dacoexec::rle::decoder decoder;
  std::array<std::byte, 2> scratch{};
  std::array<std::byte, 1> output{};
  REQUIRE(decoder.reset({ 2, 1 }, scratch).has_value());
  CHECK(*decoder.step(expanded, true, output, 20).value_if() == dacoexec::step_status::done);
  CHECK(output.front() == byte_a);
  CHECK(decoder.progress().input_bytes_ == expanded.size());
  REQUIRE(decoder.reset({ 1, 1 }, scratch).has_value());
  auto const header = std::span(expanded).first(contract::archive_header + contract::frame_header);
  CHECK(decoder.step(header, true, output, 20).error_if()->code_ == dacoexec::errc::output_limit_exceeded);
}

TEST_CASE("DRL1 distinguishes complete malformed payloads from truncated input", "[rle][archive]")
{
  namespace codec = dacoexec::detail::codec;
  namespace contract = dacoexec::test::archive;
  auto const rejects = [](bytes const &body, dacoexec::errc expected) -> void {
    auto wire = fixture("repeat.drl");
    wire.at(contract::archive_header + codec::payload_field_offset) = static_cast<std::byte>(body.size());
    wire.resize(contract::archive_header + contract::frame_header);
    wire.insert(wire.end(), body.begin(), body.end());
    dacoexec::rle::decoder decoder;
    std::array<std::byte, 4> scratch{};
    REQUIRE(decoder.reset({ 4, 4 }, scratch).has_value());
    auto const status = decoder.step(wire, true, {}, 20);
    REQUIRE(status.error_if());
    CHECK(status.error_if()->code_ == expected);
    CHECK(decoder.progress().verified_bytes_ == 0);
  };
  rejects({ run_four }, dacoexec::errc::invalid_payload);
  rejects({ std::byte{ 3 }, byte_a }, dacoexec::errc::invalid_payload);
  rejects({ run_four, byte_a, std::byte{ 0 }, byte_b }, dacoexec::errc::invalid_payload);
  rejects({ run_five, byte_a }, dacoexec::errc::invalid_payload);
  rejects({ run_three, byte_a }, dacoexec::errc::invalid_payload);
  rejects({ run_four, byte_b }, dacoexec::errc::checksum_mismatch);
}

TEST_CASE("DRL1 archives and encode views preserve independent wire bytes", "[rle][archive]")
{

  for (auto const &[name, plain] : { std::pair{ "empty.drl", bytes{} },
         std::pair{ "raw.drl", bytes{ byte_b } },
         std::pair{ "repeat.drl", bytes(4, byte_a) } }) {
    auto const wire = fixture(name);
    CHECK(rle::compress(plain) == wire);
    CHECK(test::archive::collect(plain | views::encode::rle()) == wire);
    rle::decoder decoder;
    std::array<std::byte, 4> scratch{};
    REQUIRE(decoder.reset({ 4, plain.size() }, scratch).has_value());
    test::archive::span_sink sink;
    client::range_reader pages(wire);
    CHECK(*client::drive(decoder, pages, sink).value_if() == step_status::done);
    CHECK(sink.data_ == plain);
  }
  for (auto size : { std::size_t{ 0 }, test::archive::max_block + 1 }) {
    CHECK_THROWS_MATCHES(
      rle::compress(bytes{}, { .block_size_ = size }), exception, test::error_is(errc::invalid_argument));
    CHECK_THROWS_MATCHES(
      views::encode::rle({ .block_size_ = size }), exception, test::error_is(errc::invalid_argument));
  }
}

TEST_CASE("DRL1 resets packets at full block boundaries", "[rle][archive]")
{
  namespace contract = dacoexec::test::archive;
  for (auto size : { contract::default_block, contract::max_block }) {
    bytes const plain(size + 1, byte_a);
    contract::span_sink encoded;
    auto const stats = dacoexec::rle::compress_stream(plain, encoded, { .block_size_ = size });
    CHECK(stats.frames_ == 2);
    CHECK(stats.input_bytes_ == plain.size());
    CHECK(stats.output_bytes_ == encoded.data_.size());
    REQUIRE(encoded.data_.size() > (2 * contract::frame_header) + 1);
    auto const last = encoded.data_.size() - (2 * contract::frame_header) - 1;
    CHECK(encoded.data_.at(last) == std::byte{ 0 });
    dacoexec::rle::decoder decoder;
    bytes scratch(size);
    REQUIRE(decoder.reset({ size, plain.size() }, scratch).has_value());
    contract::span_sink sink;
    dacoexec::client::range_reader pages(encoded.data_);
    CHECK(*dacoexec::client::drive(decoder, pages, sink).value_if() == dacoexec::step_status::done);
    CHECK(sink.data_ == plain);
  }
}

TEST_CASE("DRL1 views defer input and share a cursor across moves", "[rle][archive][views]")
{

  std::size_t reads = 0;
  auto const counted = std::views::transform([&](std::byte value) -> std::byte {
    ++reads;
    return value;
  });
  auto encoded = bytes(4, byte_a) | counted | views::encode::rle();
  auto cursor = encoded.begin();
  CHECK(reads == 0);
  CHECK(*cursor == std::byte{ 'D' });
  auto copy = cursor;
  auto owner = std::move(encoded);
  ++copy;
  CHECK(*cursor == std::byte{ 'R' });
  CHECK(*owner.begin() == std::byte{ 'R' });
  CHECK(reads == 0);
}

TEST_CASE("A failed DRL1 encode view stays empty", "[rle][archive][views]")
{

  auto wire = fixture("repeat.drl");
  auto throws = wire | std::views::transform([]([[maybe_unused]] std::byte value) -> std::byte {
    throw dacoexec::test::archive::source_failure{};
  });
  auto encoded = throws | views::encode::rle();
  auto position = encoded.begin();
  std::ranges::advance(position, dacoexec::test::archive::archive_header);
  CHECK_THROWS_AS(*position, dacoexec::test::archive::source_failure);
  CHECK(encoded.begin() == encoded.end());
}

TEST_CASE("DRL1 steps resume every split with bounded input and output", "[rle][decoder]")
{

  rle::decoder decoder;
  std::array<std::byte, 4> scratch{};
  auto const archive = fixture("repeat.drl");
  constexpr auto step_bound = 30;
  for (std::size_t split = 0; split <= archive.size(); ++split) {
    REQUIRE(decoder.reset({ 4, 4 }, scratch).has_value());
    bool final = false;
    std::array<std::byte, 4> delivered{};
    auto input = std::span(archive).first(split);
    for (unsigned calls = 0; calls != step_bound; ++calls) {
      std::array<std::byte, 1> output{};
      auto const status = decoder.step(input, final, output, 1);
      REQUIRE(status.has_value());
      auto const progress = decoder.progress();
      REQUIRE(progress.consumed_ <= input.size());
      input = input.subspan(progress.consumed_);
      if (progress.written_ != 0) {
        CHECK(progress.verified_bytes_ == 4);
        delivered.at(progress.delivered_bytes_ - 1) = output.front();
      }
      if (*status.value_if() == step_status::done) { break; }
      if (*status.value_if() == step_status::need_input) {
        REQUIRE_FALSE(final);
        REQUIRE(input.empty());
        input = std::span(archive).subspan(split);
        final = true;
      } else {
        CHECK(*status.value_if() == step_status::yielded);
      }
    }
    REQUIRE(decoder.progress().complete_);
    CHECK(decoder.progress().input_bytes_ == 36);
    CHECK(decoder.progress().bit_offset_ == 288);
    CHECK(decoder.progress().frames_ == 1);
    CHECK(std::ranges::count(delivered, byte_a) == 4);
  }
}

TEST_CASE("DRL1 requires END and EOF, keeps verified frames and checks limits before body reads", "[rle][decoder]")
{

  rle::decoder decoder;
  std::array<std::byte, 4> scratch{};
  std::array<std::byte, 8> output{};
  auto const repeat = fixture("repeat.drl");
  auto const raw = fixture("raw.drl");
  constexpr auto full_quota = 100U;
  constexpr auto frame_width = 13;
  constexpr auto archive_width = 8;
  constexpr auto crc_offset = 9;
  auto const run = [&](std::span<std::byte const> wire, unsigned limit = 8) -> dacoexec::result<step_status> {
    REQUIRE(decoder.reset({ 4, limit }, scratch).has_value());
    return decoder.step(wire, true, output, full_quota);
  };
  auto const over = run(std::span(repeat).first(21), 3);
  REQUIRE(over.error_if());
  CHECK(*over.error_if() == failure{ errc::output_limit_exceeded, field::plain_size, 72 });
  CHECK(decoder.progress().input_bytes_ == 21);
  CHECK(decoder.progress().written_ == 0);
  for (std::size_t size = 0; size < repeat.size(); ++size) {
    auto const status = run(std::span(repeat).first(size));
    REQUIRE(status.error_if());
    CHECK(status.error_if()->code_ == errc::truncated_archive);
    CHECK(status.error_if()->bit_offset_ == size * 8);
    CHECK(decoder.progress().written_ == (size < 23 ? 0U : 4U));
  }
  auto trailing = repeat;
  trailing.push_back(byte_a);
  CHECK(run(trailing).error_if()->code_ == errc::invalid_archive);
  CHECK(decoder.progress().written_ == 4);
  auto mixed = raw;
  mixed.resize(mixed.size() - frame_width);
  auto const start = mixed.size();
  mixed.insert(mixed.end(), repeat.begin() + archive_width, repeat.end());
  CHECK(*run(mixed).value_if() == step_status::done);
  CHECK(decoder.progress().frames_ == 2);
  CHECK(output.front() == byte_b);
  CHECK(output.at(4) == byte_a);
  CHECK(run(mixed, 4).error_if()->code_ == errc::output_limit_exceeded);
  mixed.at(start + crc_offset) ^= std::byte{ 1 };
  CHECK(run(mixed).error_if()->code_ == errc::checksum_mismatch);
  CHECK(decoder.progress().written_ == 1);
  CHECK(decoder.progress().verified_bytes_ == 1);
  CHECK(decoder.progress().frames_ == 1);
  CHECK(decoder.step({}, true, {}, 1).error_if()->code_ == errc::invalid_state);
  CHECK(decoder.progress().written_ == 0);
  CHECK(*run(repeat).value_if() == step_status::done);
}

TEST_CASE("Native driver distinguishes source and destination errors from decoder failures", "[rle][decoder]")
{

  rle::decoder decoder;
  std::array<std::byte, 4> scratch{};
  std::array<std::byte, 4> output{};
  auto const wire = fixture("repeat.drl");
  test::page_source source{ .remaining_ = wire };
  test::bounded_sink sink{ .storage_ = std::span(output).first(2) };
  REQUIRE(decoder.reset({ 4, 4 }, scratch).has_value());
  CHECK_THROWS_AS(client::drive(decoder, source, sink), test::bounded_sink::short_write);
  CHECK(sink.accepted_ == 2);
  CHECK(sink.calls_ == 1);
  CHECK(decoder.step({}, true, {}, 1).error_if()->code_ == errc::invalid_state);
  source = { .remaining_ = wire, .fail_ = true };
  sink = { .storage_ = output };
  REQUIRE(decoder.reset({ 4, 4 }, scratch).has_value());
  CHECK_THROWS_AS(client::drive(decoder, source, sink), test::page_source::read_failure);
  CHECK(sink.accepted_ == 4);
  CHECK_FALSE(decoder.progress().complete_);
}

TEST_CASE("DRL1 strict schedules agree on all fixture splits, truncations and bit flips", "[rle][decoder]")
{
  constexpr std::uint32_t seed = 0x52e491b3U;
  constexpr unsigned byte_bits = 8;
  for (auto const *name : { "empty.drl", "raw.drl", "repeat.drl", "expanded.drl", "tie.drl" }) {
    auto wire = fixture(name);
    auto const splits = [&](std::span<std::byte const> input) -> void {
      for (std::size_t split = 0; split <= input.size(); ++split) {
        REQUIRE(test::compare_rle_schedules(input, seed, split, test::schedule_limit));
      }
    };
    splits(wire);
    for (std::size_t size = 0; size < wire.size(); ++size) {
      REQUIRE(test::check_rle_input(std::span(wire).first(size)));
    }
    for (auto &value : wire) {
      for (unsigned bit = 0; bit != byte_bits; ++bit) {
        auto const mask = std::byte{ 1 } << bit;
        value ^= mask;
        splits(wire);
        value ^= mask;
      }
    }
  }
}
