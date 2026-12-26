#include "archive_contract.hpp"
#include "error_test_utils.hpp"
#include "support/native_body.hpp"
#include <algorithm>
#include <array>
#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers.hpp>
#include <cstddef>
#include <cstdint>
#include <dacoexec/detail/arithmetic/range/common.hpp>
#include <dacoexec/detail/ppm/distribution.hpp>
#include <dacoexec/detail/ppm/input_frame.hpp>
#include <dacoexec/detail/ppm/model.hpp>
#include <dacoexec/detail/ppm/payload.hpp>
#include <dacoexec/error.hpp>
#include <dacoexec/ppm.hpp>
#include <dacoexec/result.hpp>
#include <dacoexec/views.hpp>
#include <filesystem>
#include <fstream>
#include <ios>
#include <istream>
#include <iterator>
#include <optional>
#include <ranges>
#include <span>
#include <string_view>
#include <utility>
#include <vector>

namespace {
namespace payload = dacoexec::detail::ppm;
}

TEST_CASE("DPP1 orders eligible symbols by byte and puts ESC last", "[ppm]")
{
  payload::exclusions excluded;
  payload::distribution const initial(nullptr, excluded);
  CHECK(initial.total() == payload::alphabet);
  CHECK(initial.for_symbol('A').cumulative_ == 'A');
  CHECK(initial.for_slot('A').symbol_ == 'A');

  payload::context row;
  CHECK(payload::distribution(&row, excluded).total() == 0);
  for (auto symbol : { 'C', 'A', 'C', 'B' }) { row.observe(static_cast<std::uint8_t>(symbol)); }
  excluded.set('B');
  payload::distribution const values(&row, excluded);
  CHECK(values.total() == 5);
  CHECK(values.for_symbol('C').cumulative_ == 1);
  CHECK(values.for_symbol('C').frequency_ == 2);
  CHECK(values.for_slot(2).symbol_ == 'C');
  auto const escape = values.for_symbol('D');
  CHECK_FALSE(escape.symbol_);
  CHECK(escape.cumulative_ == 3);
  CHECK(escape.frequency_ == 2);
  CHECK_FALSE(values.for_slot(4).symbol_);
  values.exclude_observed(excluded);
  CHECK(payload::distribution(&row, excluded).total() == 0);
  CHECK(payload::distribution(nullptr, excluded).for_slot('A').symbol_ == 'D');
  excluded.set();
  CHECK(payload::distribution(nullptr, excluded).total() == 0);
}

TEST_CASE("DPP1 skips suffixes with no eligible bytes and rejects impossible escapes", "[ppm]")
{
  payload::context pair;
  pair.observe('A');
  auto single = pair;
  payload::context root;
  for (std::size_t i = 0; i < payload::alphabet; ++i) { root.observe(static_cast<std::uint8_t>(i)); }
  std::array const suffixes{ &pair, &single, &root };
  unsigned steps = 0;
  auto const found = payload::walk(suffixes, [&](auto const &values) -> auto {
    ++steps;
    return values.for_symbol('B').symbol_;
  });
  CHECK(found == 'B');
  CHECK(steps == 2);
  payload::suffix_cursor cursor;
  constexpr std::uint64_t position = 128;
  auto const descend = [&] {
    return cursor.advance(suffixes, payload::method::c, position, [](auto const &values) {
      return dacoexec::result<std::optional<std::uint8_t>>::success(values.for_slot(values.total() - 1).symbol_);
    });
  };
  auto const first = descend();
  REQUIRE(first.value_if());
  CHECK_FALSE(*first.value_if());
  auto const second = descend();
  REQUIRE(second.value_if());
  CHECK_FALSE(*second.value_if());
  auto const exhausted = descend();
  REQUIRE(exhausted.error_if());
  CHECK(*exhausted.error_if() == dacoexec::failure{ dacoexec::errc::invalid_payload, dacoexec::field::body, position });
}

namespace {
using bytes = std::vector<std::byte>;
constexpr std::byte byte_a{ 'A' };
}// namespace

TEST_CASE("DPP1 rescales after crossing 32768 and rounds each count up", "[ppm]")
{
  payload::context row;
  for (std::size_t i = 0; i < payload::threshold - 1; ++i) { row.observe('A'); }
  row.observe('B');
  CHECK(row.sum_ == payload::threshold);
  row.observe('C');
  CHECK(row.sum_ == (payload::threshold / 2) + 2);
  CHECK(row.distinct_ == 3);
  CHECK(row.counts_.at('C') == 1);

  bytes plain(payload::threshold + 4, byte_a);
  plain.push_back(std::byte{ 'B' });
  CHECK(dacoexec::test::valid_body<payload::packed_body>(payload::encode_payload(plain), plain.size()) == plain);
  CHECK(payload::decode_payload(payload::encode_payload(plain), plain.size()) == plain);
}

TEST_CASE("DPP1 consumes a complete range stream without model bytes", "[ppm]")
{
  bytes plain;
  for (std::size_t i = 0; i < payload::alphabet; ++i) { plain.push_back(static_cast<std::byte>(i)); }
  auto wire = payload::encode_payload(plain);
  CHECK(dacoexec::test::valid_body<payload::packed_body>(wire, plain.size()) == plain);
  CHECK(payload::decode_payload(wire, plain.size()) == plain);
  auto const reject = [&](std::span<std::byte const> input) -> void {
    CHECK(dacoexec::test::invalid_body<payload::packed_body>(input, plain.size()));
    CHECK_THROWS_MATCHES(payload::decode_payload(input, plain.size()),
      dacoexec::exception,
      dacoexec::test::error_is(dacoexec::errc::invalid_payload));
  };
  for (std::size_t i = 0; i < dacoexec::detail::arithmetic::range_flush_bytes; ++i) {
    reject(std::span(wire).first(i));
  }
  reject(std::span(wire).first(wire.size() - 1));
  wire.push_back(std::byte{});
  reject(wire);
  wire.pop_back();
  wire.front() = byte_a;
  reject(wire);
}

namespace {
auto fixture(std::filesystem::path const &name) -> bytes
{
  std::ifstream file(std::filesystem::path(DACOEXEC_FIXTURE_DIR) / "ppm" / name, std::ios::binary);
  REQUIRE(file.is_open());
  std::vector<char> const data{ std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>() };
  auto const view = std::as_bytes(std::span(data));
  return { view.begin(), view.end() };
}
}// namespace

namespace {
namespace ppm = dacoexec::ppm;
namespace contract = dacoexec::test::archive;
constexpr std::size_t sample_size = 16;

struct trace
{
  std::ifstream input_{ std::filesystem::path(DACOEXEC_FIXTURE_DIR) / "ppm" / "escape.trace" };
  std::uint32_t start_ = 0;
  std::uint32_t count_ = 0;
  std::uint32_t total_ = 0;

  // Return the last eligible slot to check the inverse interval boundary.
  auto cumulative(std::uint32_t total) -> std::uint32_t
  {
    REQUIRE(static_cast<bool>(input_ >> start_ >> count_ >> total_));
    REQUIRE(total == total_);
    return start_ + count_ - 1;
  }

  void decode(std::uint32_t start, std::uint32_t count, std::uint32_t total) const
  {
    CHECK(start == start_);
    CHECK(count == count_);
    CHECK(total == total_);
  }

  void encode(std::uint32_t start, std::uint32_t count, std::uint32_t total)
  {
    static_cast<void>(cumulative(total));
    decode(start, count, total);
  }
};
}// namespace

TEST_CASE("DPP1 matches the independent map model at every interval and escape depth", "[ppm]")
{
  // On the first Z, AB excludes X, B excludes Y and order zero escapes to -1.
  constexpr std::string_view plain = "ABXCBYABZABYABXABZABXCBYABZABYABXABZABXCBYABZABYABXABZ";
  trace forward;
  trace inverse;
  payload::probabilities encoder;
  payload::probabilities decoder;
  for (auto value : plain) {
    auto const symbol = static_cast<std::uint8_t>(value);
    encoder.encode(symbol, forward);
    REQUIRE(decoder.decode(inverse) == symbol);
  }
  CHECK((forward.input_ >> std::ws).eof());
  CHECK((inverse.input_ >> std::ws).eof());
  auto const archive = fixture("escape.dpp");
  CHECK(ppm::compress(plain) == archive);
  CHECK(std::ranges::equal(ppm::decompress(archive), std::as_bytes(std::span(plain))));
}

TEST_CASE("DPP1 selects RAW on ties and accepts expanded compressed frames", "[ppm][archive]")
{
  constexpr std::size_t tie_size = 6;
  bytes const tie(tie_size, byte_a);
  CHECK(payload::encode_payload(tie).size() == tie.size());
  CHECK(ppm::compress(tie) == fixture("tie.dpp"));
  auto const expanded = fixture("expanded.dpp");
  CHECK(ppm::decompress(expanded, { .max_frame_size_ = tie_size }) == bytes{ byte_a });
  auto const header = std::span(expanded).first(contract::archive_header + contract::frame_header);
  CHECK_THROWS_MATCHES(ppm::decompress(header, { .max_frame_size_ = tie_size - 1 }),
    dacoexec::exception,
    dacoexec::test::error_is(dacoexec::errc::output_limit_exceeded));
}

TEST_CASE("DPP1 rejects invalid range streams before publishing damaged frames", "[ppm][archive]")
{
  for (auto const *name : { "short", "trailing", "bad-endpoint", "impossible" }) {
    auto const path = std::filesystem::path(DACOEXEC_FIXTURE_DIR).parent_path().parent_path() / "fuzz_test" / "corpus"
                      / "ppm_decoder" / name;
    auto const damaged = fixture(path);
    REQUIRE(damaged.size() > contract::archive_header);
    auto archive = fixture("repeat.dpp");
    archive.resize(archive.size() - contract::frame_header);
    archive.insert(archive.end(), damaged.begin() + contract::archive_header, damaged.end());
    contract::span_sink sink;
    CHECK_THROWS_MATCHES(ppm::decompress_stream(archive, sink),
      dacoexec::exception,
      dacoexec::test::error_is(dacoexec::errc::invalid_payload));
    CHECK(sink.data_ == bytes(sample_size, byte_a));
  }
}

TEST_CASE("DPP1 follows the archive contract", "[ppm][archive]")
{
  namespace views = dacoexec::views;
  contract::check_contract(
    contract::facade{ .options_ = ppm::stream_options{},
      .limits_ = ppm::decode_options{},
      .compress_ = [](auto &source, auto options) -> auto { return ppm::compress(source, options); },
      .decompress_ = [](auto &source, auto options) -> auto { return ppm::decompress(source, options); },
      .compress_stream_ = [](auto &source, auto &&sink, auto options) -> auto {
        return ppm::compress_stream(source, sink, options);
      },
      .decompress_stream_ = [](auto &source, auto &&sink, auto options) -> auto {
        return ppm::decompress_stream(source, sink, options);
      },
      .encode_ = views::encode::ppm,
      .decode_ = views::decode::ppm },
    { .empty_ = fixture("empty.dpp"),
      .raw_ = fixture("raw.dpp"),
      .compressed_ = fixture("repeat.dpp"),
      .plain_ = bytes(sample_size, byte_a) });
}

TEST_CASE("DPP1 resets the model at full block boundaries", "[ppm][archive]")
{
  for (auto size : { contract::default_block, contract::max_block }) {
    bytes const plain(size + 1, byte_a);
    contract::span_sink encoded;
    auto const stats = dacoexec::ppm::compress_stream(plain, encoded, { .block_size_ = size });
    CHECK(stats.frames_ == 2);
    CHECK(stats.input_bytes_ == plain.size());
    CHECK(stats.output_bytes_ == encoded.data_.size());
    REQUIRE(encoded.data_.size() > (2 * contract::frame_header) + 1);
    auto const last = encoded.data_.size() - (2 * contract::frame_header) - 1;
    CHECK(encoded.data_.at(last) == std::byte{ 0 });
    CHECK(dacoexec::ppm::decompress(encoded.data_) == plain);
  }
}

TEST_CASE("DPP1 views defer input and share a cursor across moves", "[ppm][archive][views]")
{
  namespace views = dacoexec::views;
  std::size_t reads = 0;
  auto const counted = std::views::transform([&](std::byte value) -> std::byte {
    ++reads;
    return value;
  });
  auto encoded = bytes(sample_size, byte_a) | counted | views::encode::ppm();
  auto cursor = encoded.begin();
  CHECK(reads == 0);
  CHECK(*cursor == std::byte{ 'D' });
  auto copy = cursor;
  auto owner = std::move(encoded);
  ++copy;
  CHECK(*cursor == std::byte{ 'P' });
  CHECK(*owner.begin() == std::byte{ 'P' });
  CHECK(reads == 0);
  auto decoded = fixture("repeat.dpp") | counted | views::decode::ppm();
  auto first = decoded.begin();
  CHECK(reads == 0);
  CHECK(*first == byte_a);
  auto moved = std::move(decoded);
  auto shared = first;
  std::ranges::advance(shared, sample_size - 1);
  CHECK(*first == byte_a);
  CHECK(*moved.begin() == byte_a);
  ++first;
  CHECK(shared == moved.end());
}

TEST_CASE("DPP1 checks exact EOF on demand and a failed view stays empty", "[ppm][archive][views]")
{
  namespace views = dacoexec::views;
  auto wire = fixture("repeat.dpp");
  wire.push_back(byte_a);
  auto decoded = wire | views::decode::ppm();
  auto cursor = decoded.begin();
  for (std::size_t index = 0; index < sample_size; ++index) {
    CHECK(*cursor == byte_a);
    ++cursor;
  }
  CHECK_THROWS_MATCHES(
    cursor == decoded.end(), dacoexec::exception, dacoexec::test::error_is(dacoexec::errc::invalid_archive));
  CHECK(decoded.begin() == decoded.end());

  auto throws = wire | std::views::transform([]([[maybe_unused]] std::byte value) -> std::byte {
    throw dacoexec::test::archive::source_failure{};
  });
  auto encoded = throws | views::encode::ppm();
  auto position = encoded.begin();
  std::ranges::advance(position, dacoexec::test::archive::archive_header);
  CHECK_THROWS_AS(*position, dacoexec::test::archive::source_failure);
  CHECK(encoded.begin() == encoded.end());
}
