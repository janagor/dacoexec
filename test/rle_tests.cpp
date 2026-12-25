#include "../src/decoder_driver.hpp"
#include "archive_contract.hpp"
#include "error_test_utils.hpp"
#include "support/host_io.hpp"
#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers.hpp>
#include <cstddef>
#include <dacoexec/detail/codec/frame_header.hpp>
#include <dacoexec/detail/codec/stream.hpp>
#include <dacoexec/detail/rle/archive_format.hpp>
#include <dacoexec/detail/rle/decoder.hpp>
#include <dacoexec/detail/rle/packets.hpp>
#include <dacoexec/error.hpp>
#include <dacoexec/rle.hpp>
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
  contract::span_sink sink;
  auto const stats = codec::decompress_stream<format>(expanded, sink, { .max_frame_size_ = 2 });
  CHECK(sink.data_ == bytes{ byte_a });
  CHECK(stats.input_bytes_ == expanded.size());
  auto const header = std::span(expanded).first(contract::archive_header + contract::frame_header);
  CHECK_THROWS_MATCHES(codec::decompress_stream<format>(header, sink, { .max_frame_size_ = 1 }),
    dacoexec::exception,
    dacoexec::test::error_is(dacoexec::errc::output_limit_exceeded));
}

TEST_CASE("DRL1 distinguishes complete malformed payloads from truncated input", "[rle][archive]")
{
  namespace codec = dacoexec::detail::codec;
  namespace contract = dacoexec::test::archive;
  using format = dacoexec::detail::rle::stream_format;
  auto const rejects = [](bytes const &body, dacoexec::errc expected) -> void {
    auto wire = fixture("repeat.drl");
    wire.at(contract::archive_header + codec::payload_field_offset) = static_cast<std::byte>(body.size());
    wire.resize(contract::archive_header + contract::frame_header);
    wire.insert(wire.end(), body.begin(), body.end());
    contract::span_sink sink;
    CHECK_THROWS_MATCHES(
      codec::decompress_stream<format>(wire, sink, {}), dacoexec::exception, dacoexec::test::error_is(expected));
    CHECK(sink.data_.empty());
  };
  rejects({ run_four }, dacoexec::errc::invalid_payload);
  rejects({ std::byte{ 3 }, byte_a }, dacoexec::errc::invalid_payload);
  rejects({ run_four, byte_a, std::byte{ 0 }, byte_b }, dacoexec::errc::invalid_payload);
  rejects({ run_five, byte_a }, dacoexec::errc::invalid_payload);
  rejects({ run_three, byte_a }, dacoexec::errc::invalid_payload);
  rejects({ run_four, byte_b }, dacoexec::errc::checksum_mismatch);
  auto truncated = fixture("repeat.drl");
  truncated.resize(contract::archive_header + contract::frame_header + 1);
  contract::span_sink sink;
  CHECK_THROWS_MATCHES(codec::decompress_stream<format>(truncated, sink, {}),
    dacoexec::exception,
    dacoexec::test::error_is(dacoexec::errc::truncated_archive));
}

TEST_CASE("DRL1 follows the archive contract", "[rle][archive]")
{
  namespace contract = dacoexec::test::archive;
  namespace rle = dacoexec::rle;
  namespace views = dacoexec::views;
  contract::check_contract(
    contract::facade{ .options_ = rle::stream_options{},
      .limits_ = rle::decode_options{},
      .compress_ = [](auto &source, auto options) -> auto { return rle::compress(source, options); },
      .decompress_ = [](auto &source, auto options) -> auto { return rle::decompress(source, options); },
      .compress_stream_ = [](auto &source, auto &&sink, auto options) -> auto {
        return rle::compress_stream(source, sink, options);
      },
      .decompress_stream_ = [](auto &source, auto &&sink, auto options) -> auto {
        return rle::decompress_stream(source, sink, options);
      },
      .encode_ = views::encode::rle,
      .decode_ = views::decode::rle },
    { .empty_ = fixture("empty.drl"),
      .raw_ = fixture("raw.drl"),
      .compressed_ = fixture("repeat.drl"),
      .plain_ = bytes(4, byte_a) });

  auto corrupt = fixture("repeat.drl");
  corrupt.at(contract::archive_header + contract::frame_header) = run_five;
  CHECK_THROWS_MATCHES(rle::decompress(corrupt, { .max_output_bytes_ = 3 }),
    dacoexec::exception,
    dacoexec::test::error_is(dacoexec::errc::output_limit_exceeded));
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
    CHECK(dacoexec::rle::decompress(encoded.data_) == plain);
  }
}

TEST_CASE("DRL1 views defer input and share a cursor across moves", "[rle][archive][views]")
{
  namespace views = dacoexec::views;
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
  auto decoded = fixture("tie.drl") | counted | views::decode::rle();
  auto first = decoded.begin();
  CHECK(reads == 0);
  CHECK(*first == byte_a);
  auto moved = std::move(decoded);
  auto shared = first;
  std::ranges::advance(shared, 3);
  CHECK(*first == byte_b);
  CHECK(*moved.begin() == byte_b);
  ++first;
  CHECK(shared == moved.end());
}

TEST_CASE("DRL1 checks exact EOF on demand and a failed view stays empty", "[rle][archive][views]")
{
  namespace views = dacoexec::views;
  auto wire = fixture("repeat.drl");
  wire.push_back(byte_a);
  auto decoded = wire | views::decode::rle();
  auto cursor = decoded.begin();
  for (int index = 0; index < 4; ++index) {
    CHECK(*cursor == byte_a);
    ++cursor;
  }
  CHECK_THROWS_MATCHES(
    cursor == decoded.end(), dacoexec::exception, dacoexec::test::error_is(dacoexec::errc::invalid_archive));
  CHECK(decoded.begin() == decoded.end());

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
  using namespace dacoexec;
  detail::rle::decoder decoder;
  std::array<std::byte, 4> scratch{};
  auto const archive = fixture("repeat.drl");
  for (std::size_t split = 0; split <= archive.size(); ++split) {
    REQUIRE(decoder.reset({ 4, 4 }, scratch).has_value());
    bool final = false;
    std::array<std::byte, 4> delivered{};
    auto input = std::span(archive).first(split);
    for (unsigned calls = 0; calls != 30; ++calls) {
      std::array<std::byte, 1> output{};
      auto const status = decoder.step(input, final, output, 1);
      REQUIRE(status.has_value());
      auto const progress = decoder.progress();
      REQUIRE(progress.consumed_ <= input.size());
      input = input.subspan(progress.consumed_);
      if (progress.written_) {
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
  using namespace dacoexec;
  detail::rle::decoder decoder;
  std::array<std::byte, 4> scratch{};
  std::array<std::byte, 8> output{};
  auto const repeat = fixture("repeat.drl");
  auto const raw = fixture("raw.drl");
  auto const run = [&](std::span<std::byte const> wire, unsigned limit = 8) {
    REQUIRE(decoder.reset({ 4, limit }, scratch).has_value());
    return decoder.step(wire, true, output, 100);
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
    CHECK(decoder.progress().written_ == (size < 23 ? 0 : 4));
  }
  auto trailing = repeat;
  trailing.push_back(byte_a);
  CHECK(run(trailing).error_if()->code_ == errc::invalid_archive);
  CHECK(decoder.progress().written_ == 4);
  auto mixed = raw;
  mixed.resize(mixed.size() - 13);
  auto const start = mixed.size();
  mixed.insert(mixed.end(), repeat.begin() + 8, repeat.end());
  CHECK(*run(mixed).value_if() == step_status::done);
  CHECK(decoder.progress().frames_ == 2);
  CHECK(output.front() == byte_b);
  CHECK(output.at(4) == byte_a);
  CHECK(run(mixed, 4).error_if()->code_ == errc::output_limit_exceeded);
  mixed.at(start + 9) ^= std::byte{ 1 };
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
  using namespace dacoexec;
  detail::rle::decoder decoder;
  std::array<std::byte, 4> scratch{};
  std::array<std::byte, 4> output{};
  auto const wire = fixture("repeat.drl");
  test::page_source source{ wire };
  test::bounded_sink sink{ std::span(output).first(2) };
  REQUIRE(decoder.reset({ 4, 4 }, scratch).has_value());
  CHECK_THROWS_AS(client::drive(decoder, source, sink), test::bounded_sink::short_write);
  CHECK(sink.accepted_ == 2);
  CHECK(sink.calls_ == 1);
  CHECK(decoder.step({}, true, {}, 1).error_if()->code_ == errc::invalid_state);
  source = { wire, true };
  sink = { output };
  REQUIRE(decoder.reset({ 4, 4 }, scratch).has_value());
  CHECK_THROWS_AS(client::drive(decoder, source, sink), test::page_source::read_failure);
  CHECK(sink.accepted_ == 4);
  CHECK_FALSE(decoder.progress().complete_);
}
