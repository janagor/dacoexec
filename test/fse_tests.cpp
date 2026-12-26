#include "archive_contract.hpp"
#include "error_test_utils.hpp"
#include "support/native_body.hpp"
#include <algorithm>
#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers.hpp>
#include <cstddef>
#include <cstdint>
#include <dacoexec/detail/fse/count_reader.hpp>
#include <dacoexec/detail/fse/counts.hpp>
#include <dacoexec/detail/fse/input_frame.hpp>
#include <dacoexec/detail/fse/payload.hpp>
#include <dacoexec/detail/fse/reverse.hpp>
#include <dacoexec/detail/fse/table.hpp>
#include <dacoexec/detail/model/frequency.hpp>
#include <dacoexec/error.hpp>
#include <dacoexec/fse.hpp>
#include <dacoexec/result.hpp>
#include <dacoexec/views.hpp>
#include <filesystem>
#include <fstream>
#include <ios>
#include <iterator>
#include <ranges>
#include <span>
#include <string>
#include <utility>
#include <vector>

namespace {
namespace payload = dacoexec::detail::fse;
using bytes = std::vector<std::byte>;

auto fixture(std::filesystem::path const &name) -> bytes
{
  std::ifstream file(std::filesystem::path(DACOEXEC_FIXTURE_DIR) / "fse" / name, std::ios::binary);
  REQUIRE(file.is_open());
  std::vector<char> const data{ std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>() };
  auto const view = std::as_bytes(std::span(data));
  return { view.begin(), view.end() };
}
}// namespace

TEST_CASE("FSE count headers round-trip the standalone logs and low-probability slots", "[fse]")
{
  for (unsigned log = payload::min_log; log <= payload::max_log; ++log) {
    auto const block = fixture("log" + std::to_string(log) + ".body");
    auto stream = std::span(block);
    auto const freq = payload::read_counts(stream);
    REQUIRE(freq.log_ == log);
    payload::distribution parsed;
    constexpr std::uint64_t origin = 1ULL << 54U;
    auto cursor = origin;
    auto const count = payload::parse_counts(block, parsed, cursor);
    REQUIRE(count.value_if());
    CHECK(parsed.counts_ == freq.counts_);
    CHECK(cursor == origin + payload::octet * (*count.value_if()));
    bytes header;
    payload::write_counts(header, freq);
    CHECK(header.size() + stream.size() == block.size());
    CHECK(std::ranges::equal(header, std::span(block).first(header.size())));
    auto const symbols = payload::spread(freq);
    payload::transitions bounded;
    REQUIRE(bounded.build(freq, origin).has_value());
    auto const reference = payload::decoder_table(freq);
    for (std::size_t i = 0; i < reference.size(); ++i) {
      auto const expected = reference.at(i);
      auto const active = bounded.rows_.at(i);
      CHECK(active.base_ == expected.base_);
      CHECK(active.bits_ == expected.bits_);
      CHECK(active.symbol_ == expected.symbol_);
      CHECK(active.initial_ == expected.initial_);
    }
    bytes short_table(freq.size() - 1);
    auto const refused = payload::spread_into(freq, short_table, origin);
    REQUIRE(refused.error_if());
    CHECK(refused.error_if()->code_ == dacoexec::errc::capacity_exceeded);
    REQUIRE(symbols.size() == 1U << log);
    auto limit = symbols.size();
    for (std::size_t index = 0; index < freq.counts_.size(); ++index) {
      if (freq.counts_.at(index) == -1) { CHECK(symbols.at(--limit) == static_cast<std::byte>(index)); }
    }
    CHECK(limit < symbols.size());
    for (std::size_t end = 0; end < header.size(); ++end) {
      auto short_input = std::span(block).first(end);
      cursor = origin;
      auto const incomplete = payload::parse_counts(short_input, parsed, cursor);
      REQUIRE(incomplete.error_if());
      CHECK(*incomplete.error_if()
            == dacoexec::failure{
              dacoexec::errc::invalid_payload, dacoexec::field::normalized_counts, origin + payload::octet * end });
      CHECK_THROWS_MATCHES(payload::read_counts(short_input),
        dacoexec::exception,
        dacoexec::test::error_is(dacoexec::errc::invalid_payload));
    }
  }
}

TEST_CASE("FSE rejects unsupported logs, zero-run overflow, bad sums and singleton tables", "[fse]")
{
  constexpr std::byte unsupported{ 8 };
  constexpr std::byte zero_count{ 0x10 };
  constexpr std::byte ones{ 0xff };
  constexpr std::size_t too_long = 64;
  bytes overflow(too_long, ones);
  overflow.front() = zero_count;
  constexpr std::byte continuation{ 0xfe };
  overflow.at(1) = continuation;
  for (auto const &bad : { bytes{ unsupported }, overflow }) {
    auto input = std::span(bad);
    CHECK_THROWS_MATCHES(
      payload::read_counts(input), dacoexec::exception, dacoexec::test::error_is(dacoexec::errc::invalid_payload));
  }
  constexpr int size = 1U << payload::min_log;
  for (auto count : { -2, 0, 2, size }) {
    payload::distribution const freq{ .log_ = payload::min_log, .counts_ = { size - 1, count } };
    CHECK_THROWS_MATCHES(
      payload::spread(freq), dacoexec::exception, dacoexec::test::error_is(dacoexec::errc::invalid_payload));
  }
  payload::distribution const single{ .log_ = payload::min_log, .counts_ = { size } };
  CHECK_THROWS_MATCHES(
    payload::spread(single), dacoexec::exception, dacoexec::test::error_is(dacoexec::errc::invalid_payload));
}

namespace {
constexpr std::size_t sample_size = 64;
constexpr std::size_t body_offset = 21;
constexpr std::size_t end_size = 13;

auto binary(std::size_t size = sample_size) -> bytes
{
  bytes plain;
  for (std::size_t index = 0; index < size; ++index) { plain.push_back(static_cast<std::byte>(index % 2)); }
  return plain;
}

auto sample(unsigned log) -> bytes
{
  constexpr unsigned full_log = 9;
  constexpr std::byte rare{ 7 };
  auto const size = (4U << log) + 1U + (log % 2);
  bytes plain;
  if (log < full_log) {
    plain.push_back(rare);
  } else {
    for (unsigned index = 0; index < dacoexec::detail::model::alphabet_size; ++index) {
      plain.push_back(static_cast<std::byte>(index));
    }
  }
  auto const start = plain.size();
  while (plain.size() < size) { plain.push_back(static_cast<std::byte>((plain.size() - start) % 4 == 3)); }
  return plain;
}

void reject(bytes const &body, std::size_t size = sample_size)
{
  CHECK(dacoexec::test::invalid_body<payload::packed_body>(body, size));
  CHECK_THROWS_MATCHES(payload::decode_payload(body, size),
    dacoexec::exception,
    dacoexec::test::error_is(dacoexec::errc::invalid_payload));
}
}// namespace

TEST_CASE("FSE accepts odd and even standalone blocks across all logs", "[fse]")
{
  for (unsigned log = payload::min_log; log <= payload::max_log; ++log) {
    auto const plain = sample(log);
    auto const body = fixture("log" + std::to_string(log) + ".body");
    CHECK(dacoexec::test::valid_body<payload::packed_body>(body, plain.size()) == plain);
    CHECK(payload::decode_payload(body, plain.size()) == plain);
    CHECK(payload::decode_payload(payload::encode_payload(plain), plain.size()) == plain);
    reject(body, plain.size() - 1);
    reject(body, plain.size() + 1);
  }
  auto const expected = fixture("binary.dfe");
  CHECK(std::ranges::equal(payload::encode_payload(binary()),
    std::span(expected).subspan(body_offset, expected.size() - body_offset - end_size)));
  for (std::size_t size = 3; size < sample_size; ++size) {
    auto const plain = binary(size);
    CHECK(dacoexec::test::valid_body<payload::packed_body>(payload::encode_payload(plain), size) == plain);
    CHECK(payload::decode_payload(payload::encode_payload(plain), size) == plain);
  }
}

TEST_CASE("FSE requires two complete states, their initial rows and exact exhaustion", "[fse]")
{
  auto const body = payload::encode_payload(binary());
  auto stream = std::span(body);
  static_cast<void>(payload::read_counts(stream));
  auto const header = body.size() - stream.size();
  auto bad = body;
  bad.back() = std::byte{};
  reject(bad);
  bad = body;
  bad.resize(header);
  reject(bad);
  bad.push_back(std::byte{ 1 });
  reject(bad);
  bad = body;
  bad.insert(bad.begin() + static_cast<std::ptrdiff_t>(header), std::byte{});
  reject(bad);
  // Flip the last transition bit for each lane without changing bit length.
  for (auto mask : { std::byte{ 1 }, std::byte{ 2 } }) {
    bad = body;
    bad.at(header) ^= mask;
    reject(bad);
  }
}

namespace {
namespace fse = dacoexec::fse;
namespace contract = dacoexec::test::archive;
}// namespace

TEST_CASE("DFE1 uses RAW for singletons, ties and incompressible data", "[fse][archive]")
{
  constexpr std::size_t tie = 7;
  CHECK(payload::encode_payload(binary(tie)).size() == tie);
  bytes all;
  for (unsigned index = 0; index < dacoexec::detail::model::alphabet_size; ++index) {
    all.push_back(static_cast<std::byte>(index));
  }
  for (auto const &plain : { bytes(sample_size, std::byte{ 1 }), binary(tie), all }) {
    auto const wire = fse::compress(plain);
    CHECK(wire.at(contract::archive_header) == std::byte{});
    CHECK(fse::decompress(wire) == plain);
  }
  auto const larger = fixture("expanded.dfe");
  CHECK(fse::decompress(larger) == binary(4));
  CHECK_THROWS_MATCHES(fse::decompress(larger, { .max_frame_size_ = 4 }),
    dacoexec::exception,
    dacoexec::test::error_is(dacoexec::errc::output_limit_exceeded));
  auto const tiny = binary(3);
  auto const expanded = payload::encode_payload(tiny);
  REQUIRE(expanded.size() > tiny.size());
  CHECK(payload::decode_payload(expanded, tiny.size()) == tiny);
}

TEST_CASE("DFE1 rejects malformed complete bodies before frame publication", "[fse][archive]")
{
  for (auto const *name : { "unsupported-log",
         "zero-overflow",
         "singleton",
         "short-counts",
         "missing-marker",
         "short-states",
         "extra",
         "bad-last",
         "wrong-size" }) {
    auto const path = std::filesystem::path(DACOEXEC_FIXTURE_DIR).parent_path().parent_path() / "fuzz_test" / "corpus"
                      / "fse_decoder" / name;
    auto const damaged = fixture(path);
    REQUIRE(damaged.size() > contract::archive_header);
    auto archive = fixture("binary.dfe");
    archive.resize(archive.size() - contract::frame_header);
    archive.insert(archive.end(), damaged.begin() + contract::archive_header, damaged.end());
    contract::span_sink sink;
    CHECK_THROWS_MATCHES(fse::decompress_stream(archive, sink),
      dacoexec::exception,
      dacoexec::test::error_is(dacoexec::errc::invalid_payload));
    CHECK(sink.data_ == binary());
  }
}

TEST_CASE("DFE1 follows the archive contract", "[fse][archive]")
{
  namespace views = dacoexec::views;
  contract::check_contract(
    contract::facade{ .options_ = fse::stream_options{},
      .limits_ = fse::decode_options{},
      .compress_ = [](auto &source, auto options) -> auto { return fse::compress(source, options); },
      .decompress_ = [](auto &source, auto options) -> auto { return fse::decompress(source, options); },
      .compress_stream_ = [](auto &source, auto &&sink, auto options) -> auto {
        return fse::compress_stream(source, sink, options);
      },
      .decompress_stream_ = [](auto &source, auto &&sink, auto options) -> auto {
        return fse::decompress_stream(source, sink, options);
      },
      .encode_ = views::encode::fse,
      .decode_ = views::decode::fse },
    { .empty_ = fixture("empty.dfe"),
      .raw_ = fixture("raw.dfe"),
      .compressed_ = fixture("binary.dfe"),
      .plain_ = binary() });
}

TEST_CASE("DFE1 resets the model at full block boundaries", "[fse][archive]")
{
  for (auto size : { contract::default_block, contract::max_block }) {
    auto const plain = binary(size + 1);
    contract::span_sink encoded;
    auto const stats = dacoexec::fse::compress_stream(plain, encoded, { .block_size_ = size });
    CHECK(stats.frames_ == 2);
    CHECK(stats.input_bytes_ == plain.size());
    CHECK(stats.output_bytes_ == encoded.data_.size());
    REQUIRE(encoded.data_.size() > (2 * contract::frame_header) + 1);
    auto const last = encoded.data_.size() - (2 * contract::frame_header) - 1;
    CHECK(encoded.data_.at(last) == std::byte{ 0 });
    CHECK(dacoexec::fse::decompress(encoded.data_) == plain);
  }
}

TEST_CASE("DFE1 views defer input and share a cursor across moves", "[fse][archive][views]")
{
  namespace views = dacoexec::views;
  std::size_t reads = 0;
  auto const counted = std::views::transform([&](std::byte value) -> std::byte {
    ++reads;
    return value;
  });
  auto encoded = binary() | counted | views::encode::fse();
  auto cursor = encoded.begin();
  CHECK(reads == 0);
  CHECK(*cursor == std::byte{ 'D' });
  auto copy = cursor;
  auto owner = std::move(encoded);
  ++copy;
  CHECK(*cursor == std::byte{ 'F' });
  CHECK(*owner.begin() == std::byte{ 'F' });
  CHECK(reads == 0);
  auto decoded = fixture("binary.dfe") | counted | views::decode::fse();
  auto first = decoded.begin();
  CHECK(reads == 0);
  CHECK(*first == std::byte{ 0 });
  auto moved = std::move(decoded);
  auto shared = first;
  std::ranges::advance(shared, sample_size - 1);
  CHECK(*first == std::byte{ 1 });
  CHECK(*moved.begin() == std::byte{ 1 });
  ++first;
  CHECK(shared == moved.end());
}

TEST_CASE("DFE1 checks exact EOF on demand and a failed view stays empty", "[fse][archive][views]")
{
  namespace views = dacoexec::views;
  auto wire = fixture("binary.dfe");
  wire.push_back(std::byte{ 1 });
  auto decoded = wire | views::decode::fse();
  auto cursor = decoded.begin();
  for (std::size_t index = 0; index < sample_size; ++index) {
    CHECK(*cursor == static_cast<std::byte>(index % 2));
    ++cursor;
  }
  CHECK_THROWS_MATCHES(
    cursor == decoded.end(), dacoexec::exception, dacoexec::test::error_is(dacoexec::errc::invalid_archive));
  CHECK(decoded.begin() == decoded.end());

  auto throws = wire | std::views::transform([]([[maybe_unused]] std::byte value) -> std::byte {
    throw dacoexec::test::archive::source_failure{};
  });
  auto encoded = throws | views::encode::fse();
  auto position = encoded.begin();
  std::ranges::advance(position, dacoexec::test::archive::archive_header);
  CHECK_THROWS_AS(*position, dacoexec::test::archive::source_failure);
  CHECK(encoded.begin() == encoded.end());
}

TEST_CASE("FSE charges reverse reads in decoding order while retaining absolute wire positions", "[fse]")
{
  constexpr std::uint64_t start = 1ULL << 54U;
  constexpr std::uint64_t octet = 8;
  constexpr unsigned width = 5;
  constexpr unsigned first = 19;
  constexpr unsigned second = 11;
  constexpr auto bits = second | (first << width) | (1U << (2 * width));
  bytes const stream{ static_cast<std::byte>(static_cast<unsigned char>(bits)), static_cast<std::byte>(bits >> octet) };
  payload::reverse_stream reverse;
  auto logical = start;
  REQUIRE(reverse.open(stream, logical).has_value());
  CHECK(logical == start + (2 * octet) - (2 * width));
  auto const a = reverse.pop(stream, width, logical);
  REQUIRE(a.value_if());
  CHECK(*a.value_if() == first);
  CHECK(reverse.offset() == start + width);
  CHECK_FALSE(reverse.finish().has_value());
  auto const b = reverse.pop(stream, width, logical);
  REQUIRE(b.value_if());
  CHECK(*b.value_if() == second);
  CHECK(reverse.offset() == start);
  CHECK(logical == start + (2 * octet));
  CHECK(reverse.finish().has_value());
  auto const missing = reverse.pop(stream, 1, logical);
  REQUIRE(missing.error_if());
  CHECK(
    *missing.error_if() == dacoexec::failure{ dacoexec::errc::invalid_payload, dacoexec::field::entropy_state, start });
}
