#include "support/encode_cases.hpp"
#include "support/host_io.hpp"
#include "support/lz_cases.hpp"
#include "support/lz_contract.hpp"
#include "support/lz_schedules.hpp"
#include "support/lz_writer.hpp"
#include <algorithm>
#include <array>
#include <catch2/catch_test_macros.hpp>
#include <cstddef>
#include <dacoexec/detail/snappy/frame_format.hpp>
#include <dacoexec/detail/snappy/input_stream.hpp>
#include <dacoexec/detail/snappy/output_stream.hpp>
#include <dacoexec/error.hpp>
#include <dacoexec/snappy.hpp>
#include <filesystem>
#include <fstream>
#include <initializer_list>
#include <ios>
#include <iterator>
#include <ranges>
#include <span>
#include <sstream>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

namespace {
namespace codec = dacoexec::snappy;
namespace impl = dacoexec::detail::snappy;
using bytes = std::vector<std::byte>;
using dacoexec::errc;

auto read_chunk(auto &wire, auto &sink, std::size_t count) -> dacoexec::test::stream_counts
{
  return dacoexec::test::checked_stats(
    dacoexec::test::read_lz<codec::decoder>(wire, sink, { .max_output_bytes_ = count }));
}

auto chunk_error(auto &wire, auto &sink, std::size_t count) -> errc
{
  auto const status = dacoexec::test::read_lz<codec::decoder>(wire, sink, { .max_output_bytes_ = count });
  REQUIRE(status.error_if());
  return status.error_if()->code_;
}

auto stream_error(auto &wire, auto &sink, codec::limits limits = {}) -> errc
{
  auto const status = dacoexec::test::read_lz<codec::decoder>(wire, sink, limits);
  REQUIRE(status.error_if());
  return status.error_if()->code_;
}

struct consuming_sink
{
  bytes output_;

  void write(std::span<std::byte const> &data)
  {
    output_.insert(output_.end(), data.begin(), data.end());
    data = {};
  }
};
}// namespace

// NOLINTBEGIN(cppcoreguidelines-avoid-magic-numbers,readability-magic-numbers) Exact format vectors.
TEST_CASE("Snappy checksum, identifier and chunk boundaries", "[snappy]")
{
  constexpr std::string_view reference = "123456789";
  CHECK(impl::chunk_crc{}.masked() == 0xa282ead8U);
  auto const known = std::as_bytes(std::span(reference));
  for (std::size_t split = 0; split <= known.size(); ++split) {
    impl::chunk_crc checksum;
    checksum.update(known.first(split));
    checksum.update(known.subspan(split));
    CHECK(checksum.masked() == 0xc78ab0e5U);
  }
  bytes const plain(65537, std::byte{ 1 });
  consuming_sink encoded;
  auto const stats = dacoexec::test::encode_checked(plain, encoded, codec::encode_options{});
  CHECK(stats.blocks_ == 2);
  CHECK(stats.output_bytes_ == encoded.output_.size());
  CHECK(encoded.output_.at(10) == std::byte{ 0 });
  CHECK(encoded.output_.at(encoded.output_.size() - 9) == std::byte{ 1 });
  consuming_sink decoded;
  CHECK(read_chunk(encoded.output_, decoded, plain.size()).blocks_ == 2);
  CHECK(decoded.output_ == plain);
  decoded.output_.clear();
  CHECK(chunk_error(encoded.output_, decoded, 65536) == errc::output_limit_exceeded);
  CHECK(decoded.output_ == bytes(65536, std::byte{ 1 }));
  decoded.output_.clear();
  encoded.output_.back() ^= std::byte{ 1 };
  CHECK(chunk_error(encoded.output_, decoded, plain.size()) == errc::checksum_mismatch);
  CHECK(decoded.output_ == bytes(65536, std::byte{ 1 }));
}

TEST_CASE("Snappy validates identifiers, mandatory chunks, padding and size bounds", "[snappy]")
{
  consuming_sink empty;
  bytes const plain;
  static_cast<void>(dacoexec::test::encode_checked(plain, empty, codec::encode_options{ .block_size_ = 1 }));
  CHECK(empty.output_.size() == 10);
  auto const reject = [&](std::initializer_list<unsigned> suffix, errc code) -> void {
    auto data = empty.output_;
    for (auto byte : suffix) { data.push_back(static_cast<std::byte>(byte)); }
    consuming_sink sink;
    CHECK(chunk_error(data, sink, 100000) == code);
    CHECK(sink.output_.empty());
  };
  reject({ 2, 0, 0, 0 }, errc::unsupported_coder);
  reject({ 127, 0, 0, 0 }, errc::unsupported_coder);
  reject({ 255, 0, 0, 0 }, errc::invalid_archive);
  reject({ 255, 6, 0, 0, 0 }, errc::invalid_archive);
  reject({ 254, 1, 0, 0 }, errc::truncated_input);
  reject({ 1, 3, 0, 0 }, errc::invalid_payload);
  reject({ 1, 5, 0, 1 }, errc::invalid_payload);
  reject({ 0, 255, 255, 255 }, errc::invalid_payload);
  reject({ 0, 7, 0, 0, 0, 0, 0, 0, 129, 128, 4 }, errc::invalid_payload);
  auto stream = empty.output_;
  for (auto value : { 254, 2, 0, 0, 0, 0, 128, 1, 0, 0, 42 }) { stream.push_back(static_cast<std::byte>(value)); }
  stream.insert(stream.end(), empty.output_.begin(), empty.output_.end());
  consuming_sink decoded;
  auto const stats = read_chunk(stream, decoded, 0);
  CHECK(stats.input_bytes_ == stream.size());
  CHECK(stats.blocks_ == 0);
  CHECK(decoded.output_.empty());
  // An empty compressed block and an empty stored chunk each count as data.
  for (auto value : { 0, 5, 0, 0, 216, 234, 130, 162, 0, 1, 4, 0, 0, 216, 234, 130, 162 }) {
    stream.push_back(static_cast<std::byte>(value));
  }
  CHECK(read_chunk(stream, decoded, 0).blocks_ == 2);
  CHECK(decoded.output_.empty());
}

TEST_CASE("Snappy Go fixtures and their truncated prefixes", "[snappy]")
{
  auto const load = [](std::string_view name) -> bytes {
    std::ifstream file(std::filesystem::path(DACOEXEC_FIXTURE_DIR) / "snappy" / name, std::ios::binary);
    REQUIRE(file.is_open());
    std::string const data(std::istreambuf_iterator<char>{ file }, std::istreambuf_iterator<char>{});
    auto const input = std::as_bytes(std::span(data));
    return { input.begin(), input.end() };
  };
  auto const raw = load("encode.bin");
  auto const frame = load("frame.bin");
  bytes expected;
  for (unsigned i = 0; i < 100; ++i) {
    for (auto value : std::string_view("abc")) { expected.push_back(static_cast<std::byte>(value)); }
  }
  CHECK(dacoexec::test::valid_lz<codec::block_decoder>(raw) == expected);
  CHECK(dacoexec::test::valid_lz<codec::decoder>(frame) == expected);
  for (std::size_t cut = 0; cut < raw.size(); ++cut) {
    CHECK(dacoexec::test::lz_error<codec::block_decoder>(std::span(raw).first(cut)) == errc::truncated_input);
  }
  for (std::size_t cut = 0; cut < frame.size(); ++cut) {
    auto const prefix = std::span(frame).first(cut);
    if (cut == 10) {
      CHECK(dacoexec::test::valid_lz<codec::decoder>(prefix).empty());
    } else {
      CHECK(dacoexec::test::lz_error<codec::decoder>(prefix) == errc::truncated_input);
    }
  }
  auto broken = frame;
  broken.at(14) ^= std::byte{ 1 };
  consuming_sink sink;
  CHECK(stream_error(broken, sink) == errc::checksum_mismatch);
  CHECK(sink.output_.empty());
  broken.front() = std::byte{ 128 };
  CHECK(dacoexec::test::lz_error<codec::decoder>(broken) == errc::invalid_archive);
  auto joined = frame;
  joined.insert(joined.end(), frame.begin(), frame.end());
  CHECK(stream_error(joined, sink, { .max_output_bytes_ = 599 }) == errc::output_limit_exceeded);
  CHECK(sink.output_ == expected);
  CHECK(dacoexec::test::valid_lz<codec::decoder>(joined).size() == 600);
}

TEST_CASE("Snappy exact statistics and output limits across single-pass chunks", "[snappy]")
{
  for (auto count : { 0U, 1U, 65535U, 65536U, 65537U, 131072U }) {
    std::string plain(count, 'A');
    for (std::size_t i = 0; i < plain.size(); ++i) { plain.at(i) = static_cast<char>(i % 256); }
    std::istringstream input(plain);
    auto source = std::ranges::subrange(std::istreambuf_iterator<char>(input), std::istreambuf_iterator<char>{});
    std::ostringstream stream;
    auto const stats = dacoexec::test::encode_checked(source, stream, codec::encode_options{});
    auto const wire = stream.str();
    CHECK(stats.input_bytes_ == count);
    CHECK(stats.output_bytes_ == wire.size());
    CHECK(stats.blocks_ == (count + 65535U) / 65536U);
    CHECK(
      std::ranges::equal(dacoexec::test::encode_bytes<codec::encode_options>(plain), std::as_bytes(std::span(wire))));
    for (auto limit : { count, count + 1 }) {
      std::istringstream encoded(wire);
      auto data = std::ranges::subrange(std::istreambuf_iterator<char>(encoded), std::istreambuf_iterator<char>{});
      std::ostringstream output;
      auto const read = read_chunk(data, output, limit);
      CHECK(read.blocks_ == stats.blocks_);
      CHECK(read.input_bytes_ == stats.output_bytes_);
      CHECK(read.output_bytes_ == count);
      CHECK(output.str() == plain);
    }
    if (count != 0) {
      for (auto limit : { 0U, count - 1 }) {
        CHECK(dacoexec::test::lz_error<codec::decoder>(wire, { .max_output_bytes_ = limit })
              == errc::output_limit_exceeded);
      }
    }
  }
}

TEST_CASE("Snappy validates options before touching clients and propagates failures", "[snappy]")
{
  struct failing_sink
  {
    static void write([[maybe_unused]] std::span<std::byte const> data) { throw std::logic_error("sink"); }
  };

  constexpr std::string_view text = "AAAAA";
  auto broken = text | std::views::transform([](char) -> char { throw std::logic_error("source"); });
  for (auto size : { 0U, 65537U }) {
    auto const invalid =
      dacoexec::test::write_stream(broken, failing_sink{}, codec::encode_options{ .block_size_ = size });
    REQUIRE(invalid.error_if());
    CHECK(invalid.error_if()->code_ == errc::invalid_argument);
  }
  CHECK_THROWS_AS(dacoexec::test::encode_bytes<codec::encode_options>(broken), std::logic_error);
  CHECK_THROWS_AS(dacoexec::test::valid_lz<codec::decoder>(broken), std::logic_error);
  CHECK_THROWS_AS(dacoexec::test::write_stream(text, failing_sink{}, codec::encode_options{}), std::logic_error);
  CHECK_THROWS_AS(
    dacoexec::test::read_lz<codec::decoder>(dacoexec::test::encode_bytes<codec::encode_options>(text), failing_sink{}),
    std::logic_error);
  auto const plain = std::as_bytes(std::span(text));
  REQUIRE(dacoexec::test::encode_bytes<codec::block_encode_options>(plain).size() == plain.size());
  CHECK(dacoexec::test::encode_bytes<codec::encode_options>(text).at(10) == std::byte{ 1 });
  CHECK(dacoexec::test::encode_bytes<codec::encode_options>(text, { .block_size_ = 1 }).size() == 55);
  dacoexec::test::check_lz_writer<codec::block_encode_options>(
    plain, dacoexec::test::encode_bytes<codec::block_encode_options>(plain));
  dacoexec::test::check_lz_writer<codec::encode_options>(
    plain, dacoexec::test::encode_bytes<codec::encode_options>(text));
  CHECK(dacoexec::test::lz_error<codec::block_decoder>(
          dacoexec::test::encode_bytes<codec::block_encode_options>(plain), { .max_input_bytes_ = 4 })
        == errc::capacity_exceeded);
  constexpr std::array<signed char, 3> signed_bytes{ -1, 0, 1 };
  constexpr std::array<unsigned char, 3> unsigned_bytes{ 255, 0, 1 };
  constexpr std::array<char8_t, 3> utf8_bytes{ 255, 0, 1 };
  CHECK(dacoexec::test::encode_bytes<codec::encode_options>(signed_bytes)
        == dacoexec::test::encode_bytes<codec::encode_options>(unsigned_bytes));
  CHECK(dacoexec::test::encode_bytes<codec::encode_options>(utf8_bytes)
        == dacoexec::test::encode_bytes<codec::encode_options>(unsigned_bytes));
}

// NOLINTEND(cppcoreguidelines-avoid-magic-numbers,readability-magic-numbers)
TEST_CASE("Snappy incremental chunks preserve the first verified prefix", "[snappy]")
{
  bytes const input(7, std::byte{ 1 });
  auto const wire = dacoexec::test::encode_bytes<codec::encode_options>(input, { .block_size_ = 5 });
  codec::decoder decoder;
  bytes output(input.size()), scratch(input.size());
  for (std::size_t split = 0; split <= wire.size(); ++split) {
    REQUIRE(decoder.reset({ .max_output_bytes_ = input.size() }, scratch).has_value());
    auto const first = decoder.step(std::span(wire).first(split), false, output, 128);
    REQUIRE(first.value_if());
    REQUIRE(*first.value_if() == dacoexec::step_status::need_input);
    auto const last =
      decoder.step(std::span(wire).subspan(split), true, std::span(output).subspan(decoder.progress().written_), 128);
    REQUIRE(last.value_if());
    CHECK(*last.value_if() == dacoexec::step_status::done);
    CHECK(output == dacoexec::test::valid_lz<codec::decoder>(wire));
    CHECK(decoder.progress().verified_bytes_ == input.size());
    CHECK(decoder.progress().blocks_ == 2);
  }
}

TEST_CASE("Snappy corrupted packets and checksums are independent of page splits", "[snappy]")
{
  using namespace dacoexec::test;
  bytes const input(24, std::byte{ 1 });
  check_lz_splits<codec::block_decoder>(
    dacoexec::test::encode_bytes<codec::block_encode_options>(input), { .max_output_bytes_ = input.size() }, raw_error);
  check_lz_splits<codec::decoder>(dacoexec::test::encode_bytes<codec::encode_options>(input),
    { .max_output_bytes_ = input.size() },
    framed_error,
    true);
}

TEST_CASE("Snappy checked frame writer agrees on storage and checksums", "[snappy]")
{
  struct controls
  {
    std::size_t block_size_;
    std::size_t max_input_bytes_;
    std::size_t max_output_bytes_;
  };

  constexpr std::size_t maximum = impl::chunk_limit;
  for (auto size : { std::size_t{ 0 }, std::size_t{ 1 }, maximum, maximum + 1 }) {
    bytes const input(size, std::byte{ 1 });
    auto const expected = dacoexec::test::encode_bytes<codec::encode_options>(input);
    bytes actual(expected.size());
    dacoexec::test::page_source read{ .remaining_ = input };
    dacoexec::test::bounded_sink write{ .storage_ = actual };
    auto const status = impl::write_frame(read, write, controls{ maximum, size, expected.size() }, {});
    REQUIRE(status.value_if());
    CHECK(status.value_if()->blocks_ == (size + maximum - 1) / maximum);
    CHECK(status.value_if()->frames_ == 1);
    CHECK(actual == expected);
  }
}
