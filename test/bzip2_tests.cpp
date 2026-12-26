#include "support/encode_cases.hpp"
#include "support/host_io.hpp"
#include "support/lz_cases.hpp"
#include "support/lz_contract.hpp"
#include "support/lz_schedules.hpp"
#include <algorithm>
#include <array>
#include <catch2/catch_test_macros.hpp>
#include <cstddef>
#include <cstdint>
#include <dacoexec/bzip2.hpp>
#include <dacoexec/bzip2_decoder.hpp>
#include <dacoexec/decoder.hpp>
#include <dacoexec/detail/bzip2/common.hpp>
#include <dacoexec/detail/bzip2/format.hpp>
#include <dacoexec/detail/bzip2/forward.hpp>
#include <dacoexec/detail/bzip2/input_bits.hpp>
#include <dacoexec/detail/bzip2/input_block.hpp>
#include <dacoexec/detail/bzip2/input_map.hpp>
#include <dacoexec/detail/bzip2/input_stream.hpp>
#include <dacoexec/detail/bzip2/input_symbols.hpp>
#include <dacoexec/detail/bzip2/input_table.hpp>
#include <dacoexec/detail/bzip2/output_bits.hpp>
#include <dacoexec/detail/bzip2/output_block.hpp>
#include <dacoexec/detail/bzip2/records.hpp>
#include <dacoexec/detail/bzip2/symbols.hpp>
#include <dacoexec/detail/codec/encode_io.hpp>
#include <dacoexec/detail/codec/step.hpp>
#include <dacoexec/detail/io/output_sink.hpp>
#include <dacoexec/encoder.hpp>
#include <dacoexec/errc.hpp>
#include <dacoexec/result.hpp>
#include <filesystem>
#include <fstream>
#include <ios>
#include <iterator>
#include <ranges>
#include <span>
#include <sstream>
#include <stdexcept>
#include <stop_token>
#include <string>
#include <string_view>
#include <vector>

namespace {
namespace impl = dacoexec::detail::bzip2;
using bytes = std::vector<std::byte>;
using dacoexec::detail::io::iterator_sink;
using dacoexec::encode_status;
using dacoexec::errc;
using dacoexec::failure;
using dacoexec::field;
using dacoexec::result;
using dacoexec::step_status;
using dacoexec::write_result;
namespace codec = dacoexec::detail::codec;
using dacoexec::test::read_lz;
using dacoexec::test::valid_lz;
using dacoexec::test::lz_error;
using dacoexec::test::checked_stats;
using dacoexec::test::encode_bytes;
using dacoexec::test::write_stream;
namespace bz = dacoexec::bzip2;

// NOLINTBEGIN(cppcoreguidelines-avoid-magic-numbers,readability-magic-numbers) bzip2 bit offsets and boundary cases.
// Independent one-bit-at-a-time packer for synthetic Huffman descriptions.
struct bit_fixture
{
  bytes wire_;
  unsigned shift_ = 0;

  void write(unsigned value, unsigned width)
  {
    while (width != 0) {
      if (shift_ == 0) { wire_.push_back(std::byte{}); }
      wire_.back() |= static_cast<std::byte>(((value >> --width) & 1U) << (7 - shift_));
      shift_ = (shift_ + 1) % 8;
    }
  }
};
}// namespace

TEST_CASE("bzip2 first RLE splits only between records and checks the original bytes", "[bzip2]")
{
  impl::block_crc crc;
  for (char const value : std::string_view("123456789")) { crc.append(static_cast<std::byte>(value), 1); }
  CHECK(crc.value() == 0xfc891918U);
  CHECK(impl::combine(0x80000001, 7) == 4);
  for (auto count : { 1U, 2U, 3U, 4U, 5U, 254U, 255U, 256U, 510U }) {
    std::string source(count, 'A');
    bytes plain;
    std::size_t blocks = 0;
    impl::records splitter(5);
    auto emit = [&](std::span<std::byte const> block, std::uint32_t checksum) -> dacoexec::result<void> {
      ++blocks;
      REQUIRE(block.size() <= 5);
      if (block.size() == 5) { CHECK(block.back() == static_cast<std::byte>(std::min(count, 255U) - 4)); }
      auto const size = std::min(count - plain.size(), impl::max_run);
      impl::block_crc expected;
      expected.append(std::byte{ 'A' }, size);
      CHECK(checksum == expected.value());
      plain.insert(plain.end(), size, std::byte{ 'A' });
      return dacoexec::result<void>::success();
    };
    REQUIRE(splitter.feed(std::as_bytes(std::span(source)), emit).has_value());
    REQUIRE(splitter.finish(emit).has_value());
    CHECK(blocks == (count + 254) / 255);
    CHECK(std::ranges::equal(plain, std::as_bytes(std::span(source))));
  }
}

TEST_CASE("bzip2 dense MTF uses bijective zero runs and shifted ranks", "[bzip2]")
{
  impl::byte_map used;
  used.set('A').set('Z');
  impl::alphabet const table(used);
  std::string_view const last = "AAAAAZZZAA";
  auto const data = std::as_bytes(std::span(last));
  auto const symbols = impl::encode_symbols(data, table);
  CHECK(symbols == impl::symbols{ 0, 1, 2, 1, 2, 0, 3 });
  for (auto limit : { 4U, 5U, 10U }) {
    bytes column(limit);
    impl::input_symbols reader;
    bool rejected = false;
    for (auto value : symbols) {
      if (value == table.eob()) { break; }
      auto const status = reader.accept(value, table, column, 0);
      if (status.error_if() != nullptr) {
        rejected = true;
        CHECK(status.error_if()->code_ == errc::invalid_payload);
        break;
      }
    }
    CHECK(rejected == (limit < data.size()));
    if (limit == data.size()) { CHECK(std::ranges::equal(column, data)); }
  }
  bytes column(900000);
  impl::input_symbols reader;
  for (unsigned bit = 0; bit < 32; ++bit) {
    auto const status = reader.accept(impl::run_b, table, column, bit);
    if (auto const *error = status.error_if()) {
      CHECK(error->code_ == errc::invalid_payload);
      return;
    }
    while (reader.pending()) { reader.expand(column); }
  }
  FAIL("Unbounded RUNB sequence accepted");
}

namespace {
auto fixture(std::string const &name) -> bytes
{
  std::ifstream file(std::filesystem::path(DACOEXEC_FIXTURE_DIR) / "bzip2" / (name + ".bz2"), std::ios::binary);
  REQUIRE(file);
  std::string const wire(std::istreambuf_iterator<char>{ file }, {});
  auto const data = std::as_bytes(std::span(wire));
  return { data.begin(), data.end() };
}

auto decode_fixture(bytes const &wire, std::uint64_t blocks) -> bytes
{
  bytes plain;
  iterator_sink sink(std::back_inserter(plain));
  auto const stats = checked_stats(read_lz<bz::decoder>(wire, sink));
  CHECK(stats.input_bytes_ == wire.size());
  CHECK(stats.output_bytes_ == plain.size());
  CHECK(stats.blocks_ == blocks);
  return plain;
}
}// namespace

TEST_CASE("bzip2 decodes pinned reference levels, unaligned blocks, runs and members", "[bzip2]")
{
  CHECK(decode_fixture(fixture("empty"), 0).empty());
  CHECK(decode_fixture(fixture("single"), 1) == bytes{ std::byte{ 'A' } });
  CHECK(decode_fixture(fixture("concat"), 2) == bytes(2, std::byte{ 'A' }));
  CHECK(decode_fixture(fixture("runs"), 1) == bytes(255001, std::byte{ 'Z' }));
  bytes expected;
  for (unsigned i = 0; i < 210000; ++i) { expected.push_back(static_cast<std::byte>('a' + (i % 3))); }
  CHECK(decode_fixture(fixture("multi"), 3) == expected);
  expected.clear();
  for (unsigned i = 0; i < 1024; ++i) { expected.push_back(static_cast<std::byte>(i)); }
  for (unsigned level = 1; level <= 9; ++level) {
    CHECK(decode_fixture(fixture("level" + std::to_string(level)), 1) == expected);
  }
}

TEST_CASE("bzip2 validates the bit fields in the singleton trace and publishes verified blocks only", "[bzip2]")
{
  auto const member = fixture("single");
  auto const reject = [&](std::size_t bit, errc code = errc::invalid_payload, std::size_t prefix = 0) -> void {
    auto wire = member;
    wire.at(bit / 8) ^= static_cast<std::byte>(0x80U >> (bit % 8));
    bytes observed;
    iterator_sink sink(std::back_inserter(observed));
    auto const status = read_lz<bz::decoder>(wire, sink);
    REQUIRE(status.error_if());
    CHECK(status.error_if()->code_ == code);
    CHECK(observed == bytes(prefix, std::byte{ 'A' }));
  };
  reject(0, errc::invalid_archive);
  reject(31, errc::invalid_archive);
  reject(32);
  reject(80, errc::checksum_mismatch);
  reject(112, errc::unsupported_coder);
  reject(113);
  reject(136);
  reject(141);
  reject(154);
  reject(170);
  reject(172);
  reject(186);
  reject(191);
  reject(194);
  reject(198);
  reject(208);
  reject(211, errc::invalid_payload, 1);
  reject(259, errc::checksum_mismatch, 1);
  reject(295, errc::invalid_payload, 1);
  for (std::size_t length = 0; length < member.size(); ++length) {
    auto wire = std::span(member).first(length);
    bytes observed;
    iterator_sink sink(std::back_inserter(observed));
    auto const status = read_lz<bz::decoder>(wire, sink);
    REQUIRE(status.error_if());
    CHECK(status.error_if()->code_ == errc::truncated_input);
    CHECK(status.error_if()->bit_offset_ == length * 8);
    CHECK(observed.size() == (length >= 27 ? 1 : 0));
  }
  auto wire = member;
  wire.at(23) |= std::byte{ 0x18 };// two leading ones for two groups
  CHECK(lz_error<bz::decoder>(wire) == errc::invalid_payload);
  wire = member;
  wire.at(24) |= std::byte{ 0x40 };// incomplete tree
  CHECK(lz_error<bz::decoder>(wire) == errc::invalid_payload);
}

namespace {
auto encode_fixture(std::size_t level, bytes const &plain, std::uint64_t blocks) -> bytes
{
  bytes wire;
  iterator_sink sink(std::back_inserter(wire));
  auto const stats = checked_stats(write_stream(plain, sink, bz::encode_options{ .level_ = level }));
  CHECK(stats.input_bytes_ == plain.size());
  CHECK(stats.output_bytes_ == wire.size());
  CHECK(stats.blocks_ == blocks);
  CHECK(stats.members_ == 1);
  REQUIRE(wire.size() >= 14);
  CHECK(wire.at(3) == static_cast<std::byte>('0' + level));
  CHECK(decode_fixture(wire, blocks) == plain);
  return wire;
}
}// namespace

TEST_CASE("bzip2 writer budgets post-RLE bytes and packs consecutive blocks without alignment", "[bzip2]")
{
  CHECK(encode_fixture(9, {}, 0) == fixture("empty"));
  for (auto size : { 99999U, 100000U, 100001U, 200000U, 200001U }) {
    bytes plain(size);
    for (std::size_t i = 0; i < plain.size(); ++i) { plain.at(i) = static_cast<std::byte>(i % 2); }
    auto const wire = encode_fixture(1, plain, (size + 99999) / 100000);
    CHECK(wire.size() < plain.size());
  }
  // 4-byte runs expand by one byte each. A full record must fit.
  bytes plain;
  for (unsigned i = 0; i < 20000; ++i) { plain.insert(plain.end(), 4, static_cast<std::byte>(i)); }
  static_cast<void>(encode_fixture(1, plain, 1));
  plain.insert(plain.begin(), std::byte{ 1 });
  static_cast<void>(encode_fixture(1, plain, 2));
  static_cast<void>(encode_fixture(1, bytes(200000, std::byte{ 0xff }), 1));
  bytes noise;
  std::uint32_t state = 42;
  for (std::size_t i = 0; i < 4096; ++i) {
    state = (state * 1664525U) + 1013904223U;
    noise.push_back(static_cast<std::byte>(state >> 24U));
  }
  for (std::size_t level = 1; level <= 9; ++level) { static_cast<void>(encode_fixture(level, noise, 1)); }
}

TEST_CASE("bzip2 counts EOB in selector groups and rejects unused or missing selectors", "[bzip2]")
{
  // A and B in group 4. Both tables assign two bits per symbol.
  auto const decode = [](unsigned ranks, unsigned selectors) -> dacoexec::result<std::size_t> {
    bit_fixture output;
    output.write(0, 25);// flag and row
    output.write(0x0800, 16);
    output.write(0x6000, 16);
    output.write(2, 3);
    output.write(selectors, 15);
    output.write(0, selectors);
    for (unsigned i = 0; i < 2; ++i) {
      output.write(2, 5);
      output.write(0, 4);
    }
    for (unsigned i = 0; i < ranks; ++i) { output.write(2, 2); }
    output.write(3, 2);

    codec::session state;
    state.reset();
    REQUIRE(state.begin(output.wire_.size(), true, 1).has_value());
    codec::step_io pages{ .state_ = state, .input_ = output.wire_, .output_ = {} };
    impl::input_bits bits;
    impl::input_block block;
    bytes scratch(102001);
    block.begin(scratch, 100000);
    while (!block.complete()) {
      auto const step = block.advance(bits, pages);
      if (auto const *error = step.error_if()) { return result<std::size_t>::fail(*error); }
    }
    return result<std::size_t>::success(block.column().size());
  };
  auto const last = decode(49, 1);
  auto const next = decode(50, 2);
  REQUIRE(last.value_if());
  REQUIRE(next.value_if());
  CHECK(*last.value_if() == 49);
  CHECK(*next.value_if() == 50);
  for (auto const &bad : { decode(49, 2), decode(50, 1) }) {
    REQUIRE(bad.error_if());
    CHECK(*bad.error_if() == dacoexec::failure{ errc::invalid_payload, dacoexec::field::selector_count, 60 });
  }
}

TEST_CASE("bzip2 reads the maximum 20-bit Huffman codes and bounds every delta", "[bzip2]")
{
  bit_fixture output;
  output.write(1, 5);
  output.write(0, 1);
  // One symbol each at depths 1 through 19, then two at depth 20.
  for (unsigned i = 2; i <= 20; ++i) { output.write(4, 3); }
  output.write(0, 1);
  output.write(0xffffe, 20);
  output.write(0xfffff, 20);
  auto const checked = [](bytes const &encoded, unsigned count) -> dacoexec::result<void> {
    impl::input_table table;
    codec::session state;
    state.reset();
    REQUIRE(state.begin(encoded.size(), true, 1).has_value());
    codec::step_io pages{ .state_ = state, .input_ = encoded, .output_ = {} };
    impl::input_bits bits;
    impl::table_reader reader;
    for (;;) {
      REQUIRE(bits.take(pages, reader.wanted()).has_value());
      auto const parsed = reader.accept(bits, count, table);
      if (auto const *error = parsed.error_if()) { return result<void>::fail(*error); }
      if (*parsed.value_if()) { break; }
    }
    impl::code_reader code;
    for (auto expected : { 19U, 20U }) {
      for (unsigned i = 0; i < 20; ++i) {
        REQUIRE(bits.take(pages, { .width_ = 1, .operation_ = field::body }).has_value());
        auto const symbol = code.accept(bits, table);
        REQUIRE(symbol.value_if());
        REQUIRE(*symbol.value_if() == (i == 19 ? expected : impl::max_symbols));
      }
    }
    return result<void>::success();
  };
  CHECK(checked(output.wire_, 21).has_value());
  for (auto value : { 0x0eU, 0xa4U, 0xa8U }) {// 1 down to 0, 20 up to 21, initial 21
    bytes const invalid{ static_cast<std::byte>(value) };
    auto const failed = checked(invalid, 3);
    REQUIRE(failed.error_if());
    CHECK(failed.error_if()->code_ == errc::invalid_payload);
    CHECK(failed.error_if()->bit_offset_ == (value == 0xa8U ? 0U : 5U));
  }
}

namespace {
struct span_sink
{
  bytes output_;

  void write(std::span<std::byte const> &data) { output_.insert(output_.end(), data.begin(), data.end()); }
};

struct broken_sink
{
  static void write([[maybe_unused]] std::span<std::byte const> data) { throw std::logic_error("sink"); }
};
}// namespace

TEST_CASE("bzip2 streams arbitrary byte ranges and concatenated members with exact accounting", "[bzip2]")
{
  std::ostringstream wire;
  std::string const plain(65537, 'Z');
  std::istringstream input(plain);
  auto source = std::ranges::subrange(std::istreambuf_iterator<char>(input), std::istreambuf_iterator<char>{});
  auto const first = checked_stats(write_stream(source, wire, bz::encode_options{ .level_ = 1 }));
  CHECK(first.input_bytes_ == plain.size());
  CHECK(first.output_bytes_ == wire.str().size());
  CHECK(first.blocks_ == 1);
  auto const empty = checked_stats(write_stream(std::string_view{}, wire, bz::encode_options{}));
  CHECK(empty.blocks_ == 0);
  CHECK(empty.input_bytes_ == 0);
  CHECK(empty.output_bytes_ == 14);
  auto const last = checked_stats(write_stream(std::string_view("end"), wire, bz::encode_options{}));
  std::istringstream archive(wire.str());
  auto members = std::ranges::subrange(std::istreambuf_iterator<char>(archive), std::istreambuf_iterator<char>{});
  auto const expected = plain + "end";
  std::ostringstream restored;
  auto const stats = checked_stats(read_lz<bz::decoder>(members, restored, { .max_output_bytes_ = expected.size() }));
  CHECK(stats.members_ == 3);
  CHECK(restored.str() == expected);
  CHECK(stats.input_bytes_ == first.output_bytes_ + empty.output_bytes_ + last.output_bytes_);
  CHECK(stats.output_bytes_ == expected.size());
  CHECK(stats.blocks_ == 2);
  CHECK(valid_lz<bz::decoder>(fixture("empty"), { .max_output_bytes_ = 0 }).empty());
  CHECK(valid_lz<bz::decoder>(wire.str(), { .max_output_bytes_ = expected.size() + 1 }).size() == expected.size());
  span_sink prefix;
  auto const limited = read_lz<bz::decoder>(wire.str(), prefix, { .max_output_bytes_ = expected.size() - 1 });
  REQUIRE(limited.error_if());
  CHECK(limited.error_if()->code_ == errc::output_limit_exceeded);
  CHECK(std::ranges::equal(prefix.output_, std::as_bytes(std::span(plain))));
  CHECK(lz_error<bz::decoder>(wire.str(), { .max_output_bytes_ = 0 }) == errc::output_limit_exceeded);
  CHECK(lz_error<bz::decoder>(wire.str() + "junk") == errc::invalid_payload);
  CHECK(lz_error<bz::decoder>(wire.str() + "BZ") == errc::truncated_input);
}

TEST_CASE("bzip2 validates levels before I/O and propagates client exceptions", "[bzip2]")
{
  auto broken = std::views::iota(0, 1) | std::views::transform([](int) -> char { throw std::logic_error("source"); });
  for (auto level : { 0U, 10U }) {
    auto const invalid = write_stream(broken, broken_sink{}, bz::encode_options{ .level_ = level });
    REQUIRE(invalid.error_if());
    CHECK(*invalid.error_if() == dacoexec::failure{ errc::invalid_argument, dacoexec::field::level });
  }
  CHECK_THROWS_AS(encode_bytes<bz::encode_options>(broken), std::logic_error);
  CHECK_THROWS_AS(valid_lz<bz::decoder>(broken), std::logic_error);
  constexpr std::array<signed char, 3> signed_bytes{ -1, 0, 1 };
  constexpr std::array<unsigned char, 3> unsigned_bytes{ 255, 0, 1 };
  constexpr std::array<char8_t, 3> utf8_bytes{ 255, 0, 1 };
  span_sink sink;
  CHECK(checked_stats(write_stream(signed_bytes, sink, bz::encode_options{})).input_bytes_ == 3);
  CHECK(sink.output_ == encode_bytes<bz::encode_options>(unsigned_bytes));
  CHECK(sink.output_ == encode_bytes<bz::encode_options>(utf8_bytes));
  CHECK_THROWS_AS(write_stream(unsigned_bytes, broken_sink{}, bz::encode_options{}), std::logic_error);
  CHECK_THROWS_AS(read_lz<bz::decoder>(sink.output_, broken_sink{}), std::logic_error);
  bytes plain;
  CHECK(checked_stats(read_lz<bz::decoder>(sink.output_, std::back_inserter(plain))).output_bytes_ == 3);
  CHECK(std::ranges::equal(plain, std::as_bytes(std::span(unsigned_bytes))));
}

TEST_CASE("bzip2 checks the CRC on the forward BWT walk before publishing", "[bzip2]")
{
  // Last column BAB, primary row zero. A two-row cycle over three
  // steps emits ABA. The stored checksum covers BAB, the backward result.
  constexpr std::array<unsigned char, 37> wire{ 0x42,
    0x5a,
    0x68,
    0x31,
    0x31,
    0x41,
    0x59,
    0x26,
    0x53,
    0x59,
    0x93,
    0x5a,
    0x1c,
    0xb8,
    0x00,
    0x00,
    0x00,
    0x04,
    0x00,
    0x30,
    0x00,
    0x20,
    0x00,
    0x21,
    0x00,
    0x82,
    0xac,
    0x5d,
    0xc9,
    0x14,
    0xe1,
    0x42,
    0x42,
    0x4d,
    0x68,
    0x72,
    0xe0 };
  std::ostringstream sink;
  auto const damaged = read_lz<bz::decoder>(std::span(wire), sink);
  REQUIRE(damaged.error_if());
  CHECK(damaged.error_if()->code_ == errc::checksum_mismatch);
  CHECK(sink.str().empty());
}

TEST_CASE("bzip2 publishes only earlier blocks when a later block fails its CRC", "[bzip2]")
{
  auto wire = fixture("multi");
  wire.at((298 + 48) / 8) ^= std::byte{ 1 };
  std::ostringstream sink;
  auto const damaged = read_lz<bz::decoder>(wire, sink);
  REQUIRE(damaged.error_if());
  CHECK(damaged.error_if()->code_ == errc::checksum_mismatch);
  REQUIRE(sink.str().size() == 99981);
  auto const prefix = sink.str();
  auto const complete = decode_fixture(fixture("multi"), 3);
  CHECK(std::ranges::equal(std::as_bytes(std::span(prefix)), std::span(complete).first(prefix.size())));
}

namespace {
struct character_proxy
{
  char value_;

  // Conversion is implicit for the iterator's common reference with char.
  // NOLINTNEXTLINE(google-explicit-constructor,hicpp-explicit-conversions)
  operator char() const && { return value_; }
};

struct proxy_iterator
{
  using value_type = char;
  using difference_type = std::ptrdiff_t;
  using iterator_concept = std::input_iterator_tag;

  std::string_view remaining_;

  auto operator*() const -> character_proxy { return { remaining_.front() }; }

  auto operator++() -> proxy_iterator &
  {
    remaining_.remove_prefix(1);
    return *this;
  }

  void operator++(int) { ++*this; }

  auto operator==([[maybe_unused]] std::default_sentinel_t sentinel) const -> bool { return remaining_.empty(); }
};

static_assert(std::input_iterator<proxy_iterator>);
}// namespace

TEST_CASE("bzip2 preserves rvalue-only proxy conversions in single-pass sources", "[bzip2]")
{
  constexpr std::string_view plain = "aaaabbbbba";
  auto source = std::ranges::subrange(proxy_iterator{ plain }, std::default_sentinel);
  CHECK(encode_bytes<bz::encode_options>(source) == encode_bytes<bz::encode_options>(plain));
}

TEST_CASE("bzip2 MSB fields preserve partial values and exact missing positions", "[bzip2]")
{
  auto const wire = fixture("single");
  for (std::size_t cut = 4; cut <= 10; ++cut) {
    codec::session state;
    impl::input_bits bits;
    codec::step_io pages{ .state_ = state, .input_ = std::span(wire).first(cut), .output_ = {} };
    state.reset();
    REQUIRE(state.begin(cut, false, 1).has_value());
    REQUIRE(bits.take(pages, { .width_ = 32, .operation_ = field::signature }).has_value());
    CHECK(bits.value() == 0x425a6831U);
    auto const first = bits.take(pages, { .width_ = 48, .operation_ = field::block_type });
    REQUIRE(first.value_if());
    CHECK(bits.start() == 32);
    CHECK(state.progress_.bit_offset_ == 8 * cut);
    if (cut < 10) {
      REQUIRE(*first.value_if() == step_status::need_input);
      pages.input_ = std::span(wire).subspan(cut, 10 - cut);
      REQUIRE(state.begin(pages.input_.size(), true, 1).has_value());
      REQUIRE(bits.take(pages, { .width_ = 48, .operation_ = field::block_type }).has_value());
    } else {
      REQUIRE(state.begin(0, true, 1).has_value());
    }
    CHECK(bits.value() == 0x314159265359ULL);
    CHECK(bits.start() == 32);
    auto const missing = bits.take(pages, { .width_ = 32, .operation_ = field::checksum });
    REQUIRE(missing.error_if());
    CHECK(*missing.error_if() == failure{ errc::truncated_input, field::checksum, 80 });
  }
}

TEST_CASE("bzip2 RUNA and RUNB expand within a block in bounded slices", "[bzip2]")
{
  impl::byte_map used;
  used.set('A').set('Z');
  impl::alphabet const table(used);
  bytes column(10);
  impl::input_symbols reader;
  for (auto value : { 0U, 1U, 2U, 1U, 2U, 0U }) { REQUIRE(reader.accept(value, table, column, 0).has_value()); }
  constexpr std::string_view expected = "AAAAAZZZAA";
  CHECK(std::ranges::equal(column, std::as_bytes(std::span(expected))));
  auto const full = reader.accept(2, table, column, 13);
  REQUIRE(full.error_if());
  CHECK(*full.error_if() == dacoexec::failure{ errc::invalid_payload, dacoexec::field::body, 13 });

  // Fourteen RUNA symbols contribute 1 + 2 + ... + 8192 bytes.
  column.resize(16383);
  reader = {};
  for (unsigned index = 0; index < 14; ++index) {
    auto const before = reader.count();
    REQUIRE(reader.accept(0, table, column, index).has_value());
    REQUIRE(reader.count() - before <= dacoexec::detail::codec::step_slice);
    CHECK(reader.pending() == (index == 13));
  }
  reader.expand(column);
  CHECK(reader.count() == column.size());
  CHECK(std::ranges::all_of(column, [](std::byte value) -> bool { return value == std::byte{ 'A' }; }));
  auto const extra = reader.accept(1, table, column, 14);
  REQUIRE(extra.error_if());
  CHECK(extra.error_if()->bit_offset_ == 14);
}

TEST_CASE("bzip2 builds the forward permutation in unaligned slices and replays bounded runs", "[bzip2]")
{
  auto const check = [](std::string const &column, std::string const &plain) -> void {
    bytes workspace((4 * column.size()) + 1, std::byte{ 0xff });
    impl::forward_walk walk;
    walk.begin(std::as_bytes(std::span(column)), std::span(workspace).subspan(1));
    std::size_t calls = 1;
    while (!walk.prepare()) { ++calls; }
    CHECK(calls == 2 * ((column.size() + 4095) / 4096));
    for (unsigned pass = 0; pass < 2; ++pass) {
      walk.rewind(0);
      bytes output;
      while (!walk.empty()) {
        auto const record = walk.next(17);
        if (plain.empty()) {
          REQUIRE(record.error_if());
          CHECK(*record.error_if() == dacoexec::failure{ errc::invalid_payload, dacoexec::field::body, 17 });
          return;
        }
        REQUIRE(record.value_if());
        output.insert(output.end(), record.value_if()->count_, record.value_if()->value_);
      }
      CHECK(std::ranges::equal(output, std::as_bytes(std::span(plain))));
    }
  };
  check("BAB", "ABA");
  check("AAAA", "");
  check(std::string(5, '\xff'), std::string(259, '\xff'));
  check(std::string(5000, 'A'), std::string(69000, 'A'));
}

TEST_CASE("bzip2 selector ranks refer to the current table order", "[bzip2]")
{
  auto const decode = [](unsigned char unary) -> result<void> {
    // Groups 0 and 15, bytes 0 and 255, three tables and three selectors.
    std::array<unsigned char, 9> const bytes_in{
      0x80, 1, 0x80, 0, 0, 1, 0x60, 0, static_cast<unsigned char>(0xc0U | unary)
    };
    std::array<std::byte, 3> selectors{};
    codec::session state;
    state.reset();
    REQUIRE(state.begin(bytes_in.size(), true, 1).has_value());
    codec::step_io pages{ .state_ = state, .input_ = std::as_bytes(std::span(bytes_in)), .output_ = {} };
    impl::input_bits bits;
    impl::input_map map;
    for (;;) {
      REQUIRE(bits.take(pages, map.wanted()).has_value());
      auto const parsed = map.accept(bits, selectors);
      if (auto const *error = parsed.error_if()) { return result<void>::fail(*error); }
      if (*parsed.value_if()) { break; }
    }
    CHECK(map.tables() == 3);
    CHECK(map.selectors() == 3);
    CHECK(map.symbols().size_ == 2);
    CHECK(map.symbols().bytes_.at(1) == std::byte{ 255 });
    CHECK(selectors == std::array<std::byte, 3>{ std::byte{ 2 }, std::byte{ 0 }, std::byte{ 0 } });
    return result<void>::success();
  };
  CHECK(decode(0x34).has_value());// 110 10 0
  auto const bad = decode(0x38);// 111
  REQUIRE(bad.error_if());
  CHECK(*bad.error_if() == failure{ errc::invalid_payload, field::selector, 66 });
}

TEST_CASE("bzip2 checked block ends exactly at EOB before an unaligned marker", "[bzip2]")
{
  auto const input = fixture("single");
  bytes scratch(102001, std::byte{ 0xff });
  for (std::size_t split = 14; split <= 27; ++split) {
    codec::session state;
    state.reset();
    REQUIRE(state.begin(split - 14, false, 1).has_value());
    codec::step_io pages{ .state_ = state, .input_ = std::span(input).subspan(14, split - 14), .output_ = {} };
    impl::input_bits bits;
    impl::input_block block;
    block.begin(scratch, 100000);
    for (unsigned i = 0; i < 100 && !block.complete(); ++i) {
      auto const step = block.advance(bits, pages);
      REQUIRE(step.value_if());
      if (*step.value_if() == step_status::need_input) {
        REQUIRE(pages.input_.empty());
        pages.input_ = std::span(input).subspan(split);
        REQUIRE(state.begin(pages.input_.size(), true, 1).has_value());
      }
    }
    REQUIRE(block.complete());
    CHECK(block.primary() == 0);
    CHECK(block.body_bit() == 208 - 112);
    CHECK(state.progress_.bit_offset_ == 211 - 112);
    REQUIRE(block.column().size() == 1);
    CHECK(block.column().front() == std::byte{ 'A' });
  }
}

TEST_CASE("bzip2 checked streams agree with reference plaintext and verified prefixes", "[bzip2]")
{
  impl::stream_decoder decoder;
  bytes scratch(decoder.workspace_size(), std::byte{ 1 });
  for (auto const &name : { "empty", "single", "concat", "runs", "multi", "level1", "level9" }) {
    auto const wire = fixture(name);
    auto const plain = valid_lz<bz::decoder>(wire);
    bytes output(plain.size());
    REQUIRE(decoder.reset({ .max_output_bytes_ = plain.size() }, scratch).has_value());
    auto const status = decoder.step(wire, true, output, 2000000);
    REQUIRE(status.value_if());
    REQUIRE(*status.value_if() == step_status::done);
    CHECK(decoder.progress().input_bytes_ == wire.size());
    CHECK(decoder.progress().bit_offset_ == wire.size() * 8);
    CHECK(decoder.progress().verified_bytes_ == plain.size());
    CHECK(decoder.progress().delivered_bytes_ == plain.size());
    CHECK(output == plain);
    if (!plain.empty()) {
      REQUIRE(decoder.reset({ .max_output_bytes_ = plain.size() - 1 }, scratch).has_value());
      std::ranges::fill(output, std::byte{ 0xff });
      auto const failed = decoder.step(wire, true, output, 2000000);
      REQUIRE(failed.error_if());
      CHECK(failed.error_if()->code_ == errc::output_limit_exceeded);
      auto const stats = decoder.progress();
      REQUIRE(stats.delivered_bytes_ < plain.size());
      CHECK(stats.delivered_bytes_ == stats.verified_bytes_);
      CHECK(std::ranges::equal(
        std::span(output).first(stats.delivered_bytes_), std::span(plain).first(stats.delivered_bytes_)));
    }
  }
}

TEST_CASE("bzip2 replays long runs and multiple blocks across fragmented pages", "[bzip2]")
{
  for (auto const &name : { "multi", "runs" }) {
    auto const wire = fixture(name);
    bytes const expected = valid_lz<bz::decoder>(wire);
    auto input = std::span(wire);
    bytes output(expected.size());
    auto page = std::span(output);
    bz::decoder decoder;
    bytes scratch(decoder.workspace_size(), std::byte{ 0xa5 });
    REQUIRE(decoder.reset({ .max_output_bytes_ = expected.size() }, scratch).has_value());
    for (auto calls = 0U; calls < 100000; ++calls) {
      auto const status = decoder.step(
        input.first(input.empty() ? 0 : 1), input.empty(), page.first(std::min<std::size_t>(page.size(), 37)), 64);
      auto const progress = decoder.progress();
      REQUIRE(status.value_if());
      REQUIRE(progress.delivered_bytes_ <= progress.verified_bytes_);
      input = input.subspan(progress.consumed_);
      page = page.subspan(progress.written_);
      if (*status.value_if() == step_status::done) { break; }
    }
    REQUIRE(decoder.progress().complete_);
    CHECK(input.empty());
    CHECK(page.empty());
    CHECK(output == expected);
  }
}

TEST_CASE("bzip2 short members keep result and prefix stable at every split", "[bzip2]")
{
  // Catch2 combines flags into an unnamed enumerator in its CHECK macro.
  // NOLINTNEXTLINE(clang-analyzer-optin.core.EnumCastOutOfRange)
  dacoexec::test::check_lz_splits<bz::decoder>(
    fixture("single"), { .max_output_bytes_ = 1 }, dacoexec::test::framed_error, true);
}

TEST_CASE("bzip2 run records stay intact across every source split", "[bzip2]")
{
  std::string const plain = "AAA" + std::string(256, 'B') + "CCCCDD";
  auto const input = std::as_bytes(std::span(plain));
  std::array<bytes, 4> const expected{ bytes(3, std::byte{ 'A' }),
    bytes{ std::byte{ 'B' }, std::byte{ 'B' }, std::byte{ 'B' }, std::byte{ 'B' }, std::byte{ 251 }, std::byte{ 'B' } },
    bytes{ std::byte{ 'C' }, std::byte{ 'C' }, std::byte{ 'C' }, std::byte{ 'C' }, std::byte{} },
    bytes(2, std::byte{ 'D' }) };
  constexpr std::array checksums{ 0x9c70cfe8U, 0x8d3ade3fU, 0xf7b5b1c7U, 0xdca8d0ccU };
  for (std::size_t split = 0; split <= input.size(); ++split) {
    impl::records splitter(6);
    std::size_t index = 0;
    auto emit = [&](auto data, auto checksum) -> result<void> {
      CHECK(std::ranges::equal(data, expected.at(index)));
      CHECK(checksum == checksums.at(index++));
      return result<void>::success();
    };
    REQUIRE(splitter.feed(input.first(split), emit).has_value());
    REQUIRE(splitter.feed(input.subspan(split), emit).has_value());
    REQUIRE(splitter.finish(emit).has_value());
    CHECK(index == expected.size());
  }
  impl::records splitter(6);
  unsigned calls = 0;
  auto fail = [&](auto, auto) -> result<void> {
    ++calls;
    return result<void>::fail({ errc::io_error, field::output });
  };
  auto const failed = splitter.feed(input, fail);
  REQUIRE(failed.error_if());
  CHECK(failed.error_if()->code_ == errc::io_error);
  CHECK(calls == 1);
}

TEST_CASE("bzip2 MSB output spans pages and never retries a failed write", "[bzip2]")
{
  auto const run = [](std::size_t capacity, bool fail) -> result<void> {
    std::uint64_t written = 0;
    bytes wire;
    unsigned calls = 0;
    auto sink = [&](std::span<std::byte const> data) -> write_result {
      ++calls;
      if (fail) { return {}; }
      wire.insert(wire.end(), data.begin(), data.end());
      return { .accepted_ = data.size() };
    };
    impl::output_bits out(codec::encode_output{ sink, capacity, written });
    bit_fixture expected;
    for (unsigned i = 0; i < 1000; ++i) {
      out.write(i, 10);
      out.write(impl::block_marker, 48);
      expected.write(i, 10);
      expected.write(0x314159, 24);
      expected.write(0x265359, 24);
    }
    out.write(5, 3);
    expected.write(5, 3);
    auto const status = out.finish();
    if (status.has_value()) {
      CHECK(wire == expected.wire_);
      CHECK(written == expected.wire_.size());
    } else {
      auto const count = calls;
      out.write(0, 8);
      CHECK(!out.finish().has_value());
      CHECK(count == calls);
      if (fail) { CHECK(calls == 1); }
    }
    return status;
  };
  CHECK(run(7251, false).has_value());
  auto const short_cap = run(7250, false);
  REQUIRE(short_cap.error_if());
  CHECK(short_cap.error_if()->code_ == errc::output_limit_exceeded);
  auto const short_write = run(7251, true);
  REQUIRE(short_write.error_if());
  CHECK(short_write.error_if()->code_ == errc::io_error);
}

TEST_CASE("bzip2 block fields reproduce the unaligned singleton reference", "[bzip2]")
{
  std::uint64_t written = 0;
  bytes wire;
  auto sink = [&](std::span<std::byte const> data) -> write_result {
    wire.insert(wire.end(), data.begin(), data.end());
    return { .accepted_ = data.size() };
  };
  impl::output_bits out(codec::encode_output{ sink, 37, written });
  out.write(0x425a6831, 32);
  auto const empty = impl::write_block(out, {}, 0);
  REQUIRE(empty.error_if());
  CHECK(empty.error_if()->code_ == errc::invalid_argument);
  REQUIRE(impl::write_block(out, bytes{ std::byte{ 'A' } }, 0x81b02d8bU).has_value());
  out.write(0x177245385090ULL, 48);
  out.write(0x81b02d8bU, 32);
  REQUIRE(out.finish().has_value());
  CHECK(wire == fixture("single"));
}

TEST_CASE("bzip2 callback writer matches exact member bytes and honours input and output limits", "[bzip2]")
{
  bytes const input{ std::byte{ 'A' } };
  bytes const expected = fixture("single");
  // Both result alternatives contain values only. Neither can retain a pointer to the writer's counters.
  // NOLINTBEGIN(clang-analyzer-core.StackAddressEscape)
  auto const run = [&](bz::encode_options options,
                     std::size_t capacity,
                     bool fail = false,
                     std::stop_token const &stop = {}) -> result<dacoexec::encode_statistics> {
    dacoexec::test::page_source read{ .remaining_ = input, .fail_ = fail };
    bytes wire(capacity);
    dacoexec::test::bounded_sink write{ .storage_ = wire };
    auto const status = bz::encode(read, write, options, stop);
    if (auto const *stats = status.value_if(); stats && stats->status_ == encode_status::complete) {
      CHECK(stats->members_ == 1);
      CHECK(stats->blocks_ == 1);
      CHECK(stats->input_bytes_ == 1);
      CHECK(stats->output_bytes_ == expected.size());
      CHECK(wire == expected);
    }
    return status;
  };
  bz::encode_options const exact{ .level_ = 1, .max_input_bytes_ = 1, .max_output_bytes_ = expected.size() };
  auto const success = run(exact, expected.size());
  REQUIRE(success.value_if());
  REQUIRE(success.value_if()->status_ == encode_status::complete);
  auto const reject = [](auto status, errc code) -> void {
    REQUIRE(status.error_if());
    CHECK(status.error_if()->code_ == code);
  };
  reject(run({ .level_ = 1, .max_input_bytes_ = 0, .max_output_bytes_ = expected.size() }, expected.size()),
    errc::input_limit_exceeded);
  reject(run({ .level_ = 1, .max_input_bytes_ = 1, .max_output_bytes_ = expected.size() - 1 }, expected.size()),
    errc::output_limit_exceeded);
  reject(run(exact, expected.size() - 1), errc::io_error);
  reject(run(exact, expected.size(), true), errc::io_error);
  std::stop_source const stop;
  stop.request_stop();
  auto const cancelled = run(exact, 0, true, stop.get_token());
  REQUIRE(cancelled.value_if());
  CHECK(cancelled.value_if()->status_ == encode_status::cancelled);
  // NOLINTEND(clang-analyzer-core.StackAddressEscape)
}

TEST_CASE("bzip2 cancellation between the last two blocks suppresses the final block and trailer", "[bzip2]")
{
  bytes input(100001);
  for (std::size_t i = 0; i < input.size(); ++i) { input.at(i) = static_cast<std::byte>(i % 2); }
  dacoexec::test::page_source read{ .remaining_ = input };
  std::stop_source const stop;
  unsigned calls = 0;
  std::size_t accepted = 0;
  auto write = [&](std::span<std::byte const> page) -> write_result {
    if (++calls == 2) { stop.request_stop(); }
    accepted += page.size();
    return { .accepted_ = page.size() };
  };
  auto const status = bz::encode(read,
    write,
    bz::encode_options{ .level_ = 1, .max_input_bytes_ = input.size(), .max_output_bytes_ = input.size() },
    stop.get_token());
  REQUIRE(status.value_if());
  CHECK(status.value_if()->status_ == encode_status::cancelled);
  CHECK(status.value_if()->input_bytes_ == input.size());
  CHECK(status.value_if()->output_bytes_ == accepted);
  CHECK(status.value_if()->blocks_ == 1);
  CHECK(status.value_if()->members_ == 0);
  CHECK(calls == 2);
}

// NOLINTEND(cppcoreguidelines-avoid-magic-numbers,readability-magic-numbers)
