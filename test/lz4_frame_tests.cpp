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
#include <cstdint>
#include <dacoexec/decoder.hpp>
#include <dacoexec/detail/io/output_sink.hpp>
#include <dacoexec/detail/lz4/encode.hpp>
#include <dacoexec/detail/lz4/input_descriptor.hpp>
#include <dacoexec/detail/lz4/input_stream.hpp>
#include <dacoexec/detail/lz4/output_stream.hpp>
#include <dacoexec/detail/lz4/xxh32.hpp>
#include <dacoexec/detail/support/endian.hpp>
#include <dacoexec/error.hpp>
#include <dacoexec/lz4.hpp>
#include <dacoexec/result.hpp>
#include <filesystem>
#include <fstream>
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
namespace impl = dacoexec::detail::lz4;
using bytes = std::vector<std::byte>;
using dacoexec::errc;

auto descriptor_of(std::vector<unsigned char> data) -> impl::descriptor
{
  auto const status = impl::parse_descriptor(std::as_bytes(std::span(data)), 0);
  REQUIRE(status.value_if());
  return *status.value_if();
}

auto descriptor_error(std::vector<unsigned char> data) -> errc
{
  auto const status = impl::parse_descriptor(std::as_bytes(std::span(data)), 0);
  REQUIRE(status.error_if());
  return status.error_if()->code_;
}
}// namespace

// NOLINTBEGIN(cppcoreguidelines-avoid-magic-numbers,readability-magic-numbers) Independent xxHash vectors and LZ4 wire
// bytes.
TEST_CASE("LZ4 XXH32 digests match upstream across arbitrary splits", "[lz4][frame]")
{
  CHECK(impl::checksum({}) == 0x02cc5d05U);
  bytes data(79);
  for (std::size_t i = 0; i < data.size(); ++i) { data.at(i) = static_cast<std::byte>(i); }
  for (std::size_t i = 0; i <= data.size(); ++i) {
    impl::xxh32 hash;
    hash.update(std::span(data).first(i));
    hash.update({});
    hash.update(std::span(data).subspan(i));
    CHECK(hash.digest() == 0xe4df6b69U);
  }
}

TEST_CASE("LZ4 descriptor checks all FLG and BD fields and optional size", "[lz4][frame]")
{
  CHECK(descriptor_of({ 0x64, 0x40, 0xa7 }).maximum_ == 65536);
  auto const sized = descriptor_of({ 0x48, 0x70, 1, 2, 3, 4, 5, 6, 7, 8, 0xfd });
  CHECK(sized.maximum_ == 4194304);
  CHECK(sized.size_ == 0x0807060504030201ULL);
  for (auto bad : { 0U, 0x30U, 0x41U, 0x80U, 0xc0U }) {
    CHECK(descriptor_error({ 0x64, static_cast<unsigned char>(bad), 0xa7 }) == errc::invalid_archive);
  }
  CHECK(descriptor_error({ 0x84, 0x40 }) == errc::invalid_archive);
  CHECK(descriptor_error({ 0x66, 0x40 }) == errc::invalid_archive);
  CHECK(descriptor_error({ 0x65, 0x40 }) == errc::unsupported_coder);
  CHECK(descriptor_error({ 0x68, 0x40, 1 }) == errc::truncated_input);
  CHECK(descriptor_error({ 0x64, 0x40, 0 }) == errc::checksum_mismatch);
}

// NOLINTEND(cppcoreguidelines-avoid-magic-numbers,readability-magic-numbers)

// NOLINTBEGIN(cppcoreguidelines-avoid-magic-numbers,readability-magic-numbers) LZ4 wire bytes, sizes and offsets.
namespace {
using dacoexec::detail::io::iterator_sink;

void append(bytes &wire, std::uint32_t field)
{
  for (auto byte : dacoexec::detail::support::write_u32_le(field)) { wire.push_back(byte); }
}

auto unpack(bytes const &wire, std::uint64_t blocks, dacoexec::lz4::limits options = {}) -> bytes
{
  bytes result;
  iterator_sink sink(std::back_inserter(result));
  auto const stats =
    dacoexec::test::checked_stats(dacoexec::test::read_lz<dacoexec::lz4::decoder>(wire, sink, options));
  CHECK(stats.blocks_ == blocks);
  CHECK(stats.input_bytes_ == wire.size());
  CHECK(stats.output_bytes_ == result.size());
  return result;
}

auto unpack_error(bytes const &wire, std::uint64_t, dacoexec::lz4::limits limits = {}) -> errc
{ return dacoexec::test::lz_error<dacoexec::lz4::decoder>(wire, limits); }

auto pack(bytes const &plain, std::size_t maximum = 65536) -> bytes
{
  bytes wire;
  iterator_sink sink(std::back_inserter(wire));
  auto const stats =
    dacoexec::test::encode_checked(plain, sink, dacoexec::lz4::encode_options{ .block_size_ = maximum });
  CHECK(stats.input_bytes_ == plain.size());
  CHECK(stats.output_bytes_ == wire.size());
  CHECK(stats.blocks_ == (plain.size() + maximum - 1) / maximum);
  return wire;
}

auto header(std::byte flags, std::uint32_t size) -> bytes
{
  bytes wire;
  append(wire, impl::frame_magic);
  wire.push_back(flags | impl::content_size);
  wire.push_back(std::byte{ 0x40 });
  append(wire, size);
  append(wire, 0);
  wire.push_back(impl::header_check(std::span(wire).subspan(4)));
  return wire;
}

auto linked(std::byte flags, std::uint32_t size) -> bytes
{
  auto wire = header(flags | impl::block_check, size);
  append(wire, 0x80000001);
  wire.push_back(std::byte{ 'A' });
  append(wire, impl::checksum(std::span(wire).last(1)));
  append(wire, 0x80000000);
  append(wire, 0x02cc5d05);
  // Match seven bytes at distance one, then five literals.
  append(wire, 9);
  append(wire, 0x50000103);
  wire.insert(wire.end(), 5, std::byte{ 'A' });
  append(wire, impl::checksum(std::span(wire).last(9)));
  append(wire, 0);
  return wire;
}
}// namespace

TEST_CASE("LZ4 frames consume linked history from stored blocks and check sizes and checksums", "[lz4][frame]")
{
  auto wire = linked(impl::version, 13);
  CHECK(unpack(wire, 3, { .max_output_bytes_ = 13 }) == bytes(13, std::byte{ 'A' }));
  CHECK(unpack_error(linked(impl::version | impl::independent, 13), 3) == errc::invalid_payload);
  for (auto size : { 12U, 14U }) { CHECK(unpack_error(linked(impl::version, size), 3) == errc::invalid_payload); }
  CHECK(unpack_error(wire, 3, { .max_output_bytes_ = 12 }) == errc::output_limit_exceeded);
  for (auto index : { 20U, 28U, 45U }) {
    auto invalid = wire;
    invalid.at(index) ^= std::byte{ 1 };
    CHECK(unpack_error(invalid, 3) == errc::checksum_mismatch);
  }
  for (std::size_t cut = 0; cut < wire.size(); ++cut) {
    CHECK(
      unpack_error(bytes(wire.begin(), wire.begin() + static_cast<std::ptrdiff_t>(cut)), 3) == errc::truncated_input);
  }
}

TEST_CASE("LZ4 frame writer checks all block maxima and emits independent blocks", "[lz4][frame]")
{
  for (auto maximum : impl::maxima) {
    bytes const plain(maximum + 1, std::byte{ 'B' });
    auto const wire = pack(plain, maximum);
    CHECK(wire.at(4) == std::byte{ 0x64 });
    auto const id = impl::checked_id(maximum);
    REQUIRE(id.value_if());
    CHECK(wire.at(5) == *id.value_if());
    CHECK(wire.size() < maximum);
    CHECK(unpack(wire, 2, { .max_output_bytes_ = plain.size() }) == plain);
    CHECK(unpack_error(wire, 2, { .max_output_bytes_ = maximum }) == errc::output_limit_exceeded);
  }
  CHECK_FALSE(impl::checked_id(0).has_value());
  CHECK(unpack(pack({}), 0, { .max_output_bytes_ = 0 }).empty());
  auto corrupt = pack(bytes(1));
  corrupt.back() ^= std::byte{ 1 };
  CHECK(unpack_error(corrupt, 1) == errc::checksum_mismatch);
  for (auto field : { 65537U, 0x80010001U }) {
    auto invalid = header(impl::version, 0);
    append(invalid, field);
    CHECK(unpack_error(invalid, 1) == errc::invalid_payload);
  }
  auto oversized = header(impl::version, 65537);
  auto const encoded = dacoexec::test::encode_bytes<dacoexec::lz4::block_encode_options>(bytes(65537));
  append(oversized, static_cast<std::uint32_t>(encoded.size()));
  oversized.insert(oversized.end(), encoded.begin(), encoded.end());
  CHECK(unpack_error(oversized, 1) == errc::invalid_payload);
}

TEST_CASE("LZ4 frames reset history and skip only complete length-bounded frames", "[lz4][frame]")
{
  bytes skip;
  append(skip, 0x184d2a5f);
  append(skip, 4);
  append(skip, impl::frame_magic);
  CHECK(unpack_error(skip, 0) == errc::truncated_input);
  auto wire = skip;
  auto const first = pack(bytes(1));
  for (auto const &chunk : { first, skip, pack({}), first, skip }) {
    wire.insert(wire.end(), chunk.begin(), chunk.end());
  }
  CHECK(unpack(wire, 2, { .max_output_bytes_ = 2 }) == bytes(2));
  CHECK(unpack_error(wire, 2, { .max_output_bytes_ = 1 }) == errc::output_limit_exceeded);
  wire.pop_back();
  CHECK(unpack_error(wire, 2) == errc::truncated_input);
  wire = first;
  auto const second = linked(impl::version, 12);
  wire.insert(wire.end(), second.begin(), second.begin() + 15);
  wire.insert(wire.end(), second.begin() + 32, second.end());
  CHECK(unpack_error(wire, 2) == errc::invalid_payload);
  wire = first;
  append(wire, 0);
  CHECK(unpack_error(wire, 1) == errc::invalid_payload);
  CHECK(unpack_error(bytes(4), 0) == errc::invalid_archive);
}

// NOLINTEND(cppcoreguidelines-avoid-magic-numbers,readability-magic-numbers)
namespace {
namespace wrapped = dacoexec::lz4;

auto stream_error(auto &wire, auto &sink) -> errc
{
  auto const status = dacoexec::test::read_lz<wrapped::decoder>(wire, sink);
  REQUIRE(status.error_if());
  return status.error_if()->code_;
}

// Template deduction requires an actual span, even for the fixed-size framing bytes.
struct span_sink
{
  bytes output_;

  template<std::size_t extent> void write(std::span<std::byte const, extent> data)
  { output_.insert(output_.end(), data.begin(), data.end()); }
};

static_assert(dacoexec::detail::io::byte_output_sink<span_sink>);

struct consuming_sink
{
  bytes output_;

  void write(std::span<std::byte const> &data)
  {
    output_.insert(output_.end(), data.begin(), data.end());
    data = {};
  }
};

static_assert(dacoexec::detail::io::byte_output_sink<consuming_sink>);

struct throwing_sink
{
  static void write([[maybe_unused]] std::span<std::byte const> data) { throw std::logic_error("sink"); }
};
}// namespace

TEST_CASE("lz4 sends the entire stream to sinks that deduce the span extent", "[lz4]")
{
  constexpr std::string_view plain = "Wikipedia";
  span_sink wire;
  auto const encoded = dacoexec::test::encode_checked(plain, wire, wrapped::encode_options{});
  CHECK(wire.output_ == dacoexec::test::encode_bytes<dacoexec::lz4::encode_options>(plain));
  CHECK(encoded.output_bytes_ == wire.output_.size());
  span_sink decoded;
  auto const stats = dacoexec::test::checked_stats(dacoexec::test::read_lz<wrapped::decoder>(wire.output_, decoded));
  CHECK(std::ranges::equal(decoded.output_, std::as_bytes(std::span(plain))));
  CHECK(stats.output_bytes_ == plain.size());
}

TEST_CASE("LZ4 frame sinks can consume their span by mutable reference", "[lz4][frame]")
{
  bytes const plain(impl::maxima.front() + 1, std::byte{ 'A' });
  consuming_sink wire;
  auto const encoded = dacoexec::test::encode_checked(plain, wire, wrapped::encode_options{});
  CHECK(encoded.output_bytes_ == wire.output_.size());
  CHECK(wire.output_ == dacoexec::test::encode_bytes<dacoexec::lz4::encode_options>(plain));
  consuming_sink decoded;
  auto const stats = dacoexec::test::checked_stats(dacoexec::test::read_lz<wrapped::decoder>(wire.output_, decoded));
  CHECK(stats.blocks_ == 2);
  CHECK(stats.output_bytes_ == plain.size());
  CHECK(decoded.output_ == plain);
}

TEST_CASE("lz4 validates options before I/O, propagates client failures and publishes before checksum validation",
  "[lz4]")
{
  constexpr std::string_view plain = "late checksum";
  auto broken = plain | std::views::transform([](char) -> char { throw std::logic_error("source"); });
  for (auto size : { std::size_t{ 0 }, impl::maxima.front() + 1 }) {
    auto const invalid =
      dacoexec::test::write_stream(broken, throwing_sink{}, wrapped::encode_options{ .block_size_ = size });
    REQUIRE(invalid.error_if());
    CHECK(invalid.error_if()->code_ == errc::invalid_argument);
  }
  CHECK_THROWS_AS(dacoexec::test::encode_bytes<dacoexec::lz4::encode_options>(broken), std::logic_error);
  CHECK_THROWS_AS(dacoexec::test::valid_lz<wrapped::decoder>(broken), std::logic_error);
  CHECK_THROWS_AS(dacoexec::test::write_stream(plain, throwing_sink{}, wrapped::encode_options{}), std::logic_error);
  auto wire = dacoexec::test::encode_bytes<dacoexec::lz4::encode_options>(plain);
  CHECK_THROWS_AS(dacoexec::test::read_lz<wrapped::decoder>(wire, throwing_sink{}), std::logic_error);
  wire.back() ^= std::byte{ 1 };
  std::ostringstream output;
  CHECK(stream_error(wire, output) == errc::checksum_mismatch);
  CHECK(output.str() == plain);
  constexpr std::array<signed char, 3> signed_bytes{ -1, 0, 1 };
  constexpr std::array<unsigned char, 3> unsigned_bytes{ 255, 0, 1 };
  constexpr std::array<char8_t, 3> utf8_bytes{ 255, 0, 1 };
  CHECK(dacoexec::test::encode_bytes<dacoexec::lz4::encode_options>(signed_bytes)
        == dacoexec::test::encode_bytes<dacoexec::lz4::encode_options>(unsigned_bytes));
  CHECK(dacoexec::test::encode_bytes<dacoexec::lz4::encode_options>(utf8_bytes)
        == dacoexec::test::encode_bytes<dacoexec::lz4::encode_options>(unsigned_bytes));
}

// NOLINTBEGIN(cppcoreguidelines-avoid-magic-numbers,readability-magic-numbers) Fixture and block sizes.
TEST_CASE("LZ4F fixture is decoded from a single-pass source", "[lz4][frame]")
{
  std::ifstream file(std::filesystem::path(DACOEXEC_FIXTURE_DIR) / "lz4" / "frame.bin", std::ios::binary);
  REQUIRE(file.is_open());
  auto source = std::ranges::subrange(std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>{});
  std::ostringstream stream;
  auto const stats = dacoexec::test::checked_stats(dacoexec::test::read_lz<wrapped::decoder>(source, stream));
  CHECK(stats.input_bytes_ == 27);
  CHECK(stats.blocks_ == 1);
  CHECK(stats.output_bytes_ == 300);
  CHECK(stream.str() == std::string(300, 'A'));
}

TEST_CASE("LZ4 public streams store ties and count exact and partial blocks", "[lz4][frame]")
{
  constexpr std::string_view tie = "AAAAAbcdefghi";
  REQUIRE(dacoexec::test::encode_bytes<dacoexec::lz4::block_encode_options>(std::as_bytes(std::span(tie))).size()
          == tie.size());
  auto const stored = dacoexec::test::encode_bytes<dacoexec::lz4::encode_options>(tie);
  CHECK(stored.at(10) == std::byte{ 0x80 });
  CHECK(dacoexec::test::encode_bytes<dacoexec::lz4::encode_options>(tie) == stored);
  auto const maximum = wrapped::encode_options{}.block_size_;
  for (auto count : { maximum - 1, maximum, maximum + 1, maximum * 2 }) {
    std::string plain(count, 'A');
    for (std::size_t i = 0; i < plain.size(); ++i) { plain.at(i) = static_cast<char>(i % 256); }
    std::istringstream input(plain);
    auto source = std::ranges::subrange(std::istreambuf_iterator<char>(input), std::istreambuf_iterator<char>{});
    std::ostringstream stream;
    auto const stats = dacoexec::test::encode_checked(source, stream, wrapped::encode_options{});
    CHECK(stats.input_bytes_ == count);
    CHECK(stats.output_bytes_ == stream.str().size());
    CHECK(stats.blocks_ == (count + maximum - 1) / maximum);
    for (auto limit : { count, count + 1 }) {
      span_sink sink;
      auto const read = dacoexec::test::checked_stats(
        dacoexec::test::read_lz<wrapped::decoder>(stream.str(), sink, { .max_output_bytes_ = limit }));
      CHECK(read.blocks_ == stats.blocks_);
      CHECK(read.input_bytes_ == stats.output_bytes_);
      CHECK(read.output_bytes_ == count);
      CHECK(std::ranges::equal(sink.output_, std::as_bytes(std::span(plain))));
    }
    for (auto limit : { std::size_t{ 0 }, count - 1 }) {
      CHECK(dacoexec::test::lz_error<wrapped::decoder>(stream.str(), { .max_output_bytes_ = limit })
            == errc::output_limit_exceeded);
    }
  }
}

TEST_CASE("LZ4 rejects damaged blocks before publishing and streams history across short blocks", "[lz4][frame]")
{
  auto bad = linked(impl::version, 13);
  bad.at(45) ^= std::byte{ 1 };
  span_sink output;
  CHECK(stream_error(bad, output) == errc::checksum_mismatch);
  CHECK(output.output_ == bytes{ std::byte{ 'A' } });
  auto wire = header(impl::version, (3 * 60000) + 12);
  for (auto value : { 'A', 'B', 'C' }) {
    append(wire, 0x80000000U + 60000);
    wire.insert(wire.end(), 60000, static_cast<std::byte>(value));
  }
  append(wire, 9);
  append(wire, 0x50ffff03);
  wire.insert(wire.end(), 5, std::byte{ 'Z' });
  append(wire, 0);
  auto const plain = dacoexec::test::valid_lz<wrapped::decoder>(wire);
  REQUIRE(plain.size() == 180012);
  CHECK(plain.at(180000) == std::byte{ 'B' });
  CHECK(plain.at(180006) == std::byte{ 'B' });
  CHECK(plain.back() == std::byte{ 'Z' });
}

TEST_CASE("LZ4 checks the block maximum before reading the first block", "[lz4][frame]")
{
  wrapped::decoder decoder;
  for (auto limit : { 0U, 4194305U }) {
    wrapped::limits const invalid{ .max_block_size_ = limit };
    CHECK(wrapped::decoder::workspace_size(invalid) == 0);
    auto const reset = decoder.reset(invalid, {});
    REQUIRE(reset.error_if());
    CHECK(*reset.error_if() == dacoexec::failure{ errc::invalid_argument, dacoexec::field::limits });
    auto const inactive = decoder.step({}, true, {}, 1);
    REQUIRE(inactive.error_if());
    CHECK(inactive.error_if()->code_ == errc::invalid_state);
  }
  auto const wire = pack(bytes{ std::byte{ 'A' } });
  REQUIRE(wire.at(5) == std::byte{ 0x40 });
  constexpr wrapped::limits short_limit{ .max_block_size_ = 65535 };
  bytes scratch(wrapped::decoder::workspace_size(short_limit));
  bytes output(1);
  REQUIRE(decoder.reset(short_limit, scratch).has_value());
  auto const failed = decoder.step(wire, true, output, 64);
  REQUIRE(failed.error_if());
  CHECK(*failed.error_if() == dacoexec::failure{ errc::capacity_exceeded, dacoexec::field::window, 40 });
  CHECK(decoder.progress().input_bytes_ == 7);
  CHECK(decoder.progress().decoded_bytes_ == 0);
  CHECK(decoder.progress().delivered_bytes_ == 0);
}

TEST_CASE("LZ4 content checks advance only a contiguous verified prefix", "[lz4][frame]")
{
  auto const checked = pack(bytes{ std::byte{ 'A' } });
  REQUIRE(checked.at(4) == std::byte{ 0x64 });
  constexpr wrapped::limits limits{ .max_block_size_ = 65536 };
  wrapped::decoder decoder;
  bytes scratch(wrapped::decoder::workspace_size(limits));
  bytes output(1);
  REQUIRE(decoder.reset(limits, scratch).has_value());
  auto const incomplete = decoder.step(std::span(checked).first(checked.size() - 1), false, output, 64);
  REQUIRE(incomplete.value_if());
  CHECK(*incomplete.value_if() == dacoexec::step_status::need_input);
  CHECK(output.front() == std::byte{ 'A' });
  CHECK(decoder.progress().delivered_bytes_ == 1);
  CHECK(decoder.progress().verified_bytes_ == 0);
  CHECK(decoder.progress().frames_ == 0);
  auto const complete = decoder.step(std::span(checked).last(1), false, {}, 64);
  REQUIRE(complete.value_if());
  CHECK(*complete.value_if() == dacoexec::step_status::need_input);
  CHECK(decoder.progress().verified_bytes_ == 1);
  CHECK(decoder.progress().frames_ == 1);

  SECTION("A damaged second checksum preserves the verified first frame")
  {
    auto damaged = checked;
    damaged.back() ^= std::byte{ 1 };
    auto const failed = decoder.step(damaged, true, output, 64);
    REQUIRE(failed.error_if());
    CHECK(*failed.error_if()
          == dacoexec::failure{
            errc::checksum_mismatch, dacoexec::field::checksum, (checked.size() + damaged.size() - 4) * 8 });
    CHECK(decoder.progress().delivered_bytes_ == 2);
    CHECK(decoder.progress().verified_bytes_ == 1);
    CHECK(decoder.progress().frames_ == 1);
  }

  SECTION("A later content checksum cannot verify an intervening unchecked frame")
  {
    auto unchecked = header(impl::version, 1);
    append(unchecked, 0x80000001);
    unchecked.push_back(std::byte{ 'B' });
    append(unchecked, 0);
    auto const middle = decoder.step(unchecked, false, output, 64);
    REQUIRE(middle.value_if());
    CHECK(*middle.value_if() == dacoexec::step_status::need_input);
    CHECK(output.front() == std::byte{ 'B' });
    CHECK(decoder.progress().delivered_bytes_ == 2);
    CHECK(decoder.progress().verified_bytes_ == 1);
    auto const done = decoder.step(checked, true, output, 64);
    REQUIRE(done.value_if());
    CHECK(*done.value_if() == dacoexec::step_status::done);
    CHECK(output.front() == std::byte{ 'A' });
    CHECK(decoder.progress().frames_ == 3);
    CHECK(decoder.progress().delivered_bytes_ == 3);
    CHECK(decoder.progress().verified_bytes_ == 1);
  }
}

// NOLINTEND(cppcoreguidelines-avoid-magic-numbers,readability-magic-numbers)

TEST_CASE("LZ4 checked frames retain bounded history across every split", "[lz4]")
{
  auto const wire = linked(impl::version, 13);
  wrapped::decoder decoder;
  bytes scratch(decoder.workspace_size({ .max_block_size_ = impl::maxima.front() }), std::byte{ 1 });
  bytes output(13);
  for (std::size_t split = 0; split <= wire.size(); ++split) {
    REQUIRE(decoder.reset({ .max_output_bytes_ = 13, .max_block_size_ = impl::maxima.front() }, scratch).has_value());
    auto const first = decoder.step(std::span(wire).first(split), false, output, 128);
    REQUIRE(first.value_if());
    REQUIRE(*first.value_if() == dacoexec::step_status::need_input);
    auto const last =
      decoder.step(std::span(wire).subspan(split), true, std::span(output).subspan(decoder.progress().written_), 128);
    REQUIRE(last.value_if());
    REQUIRE(*last.value_if() == dacoexec::step_status::done);
    CHECK(decoder.progress().verified_bytes_ == 13);
    CHECK(output == unpack(wire, 3));
  }
}

TEST_CASE("LZ4 damaged raw and framed sequences are independent of page splits", "[lz4]")
{
  using namespace dacoexec::test;
  bytes const input(24, std::byte{ 'A' });
  check_lz_writer<wrapped::encode_options>(input, dacoexec::test::encode_bytes<dacoexec::lz4::encode_options>(input));
  check_lz_splits<wrapped::block_decoder>(dacoexec::test::encode_bytes<dacoexec::lz4::block_encode_options>(input),
    { .max_output_bytes_ = input.size() },
    raw_error);
  check_lz_splits<wrapped::decoder>(dacoexec::test::encode_bytes<dacoexec::lz4::encode_options>(input),
    { .max_output_bytes_ = input.size() },
    framed_error);
}

TEST_CASE("LZ4 checked frame writer agrees on storage and checksums", "[lz4]")
{
  struct controls
  {
    std::size_t block_size_;
    std::size_t max_input_bytes_;
    std::size_t max_output_bytes_;
  };

  auto const maximum = impl::maxima.front();
  for (auto size : { std::size_t{ 0 }, std::size_t{ 1 }, maximum, maximum + 1 }) {
    bytes const input(size, std::byte{ 1 });
    auto const expected = pack(input);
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
