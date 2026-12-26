#include "archive_contract.hpp"
#include "support/archive_cases.hpp"
#include "support/encode_cases.hpp"
#include "support/native_body.hpp"
#include "support/native_contract.hpp"
#include "support/native_encode.hpp"
#include <algorithm>
#include <array>
#include <catch2/catch_test_macros.hpp>
#include <cstddef>
#include <cstdint>
#include <dacoexec/detail/arithmetic/range/input_frame.hpp>
#include <dacoexec/detail/arithmetic/range/parameters.hpp>
#include <dacoexec/detail/codec/native_fields.hpp>
#include <dacoexec/detail/ppm/distribution.hpp>
#include <dacoexec/detail/ppm/input_frame.hpp>
#include <dacoexec/detail/ppm/pack.hpp>
#include <dacoexec/errc.hpp>
#include <dacoexec/ppm.hpp>
#include <dacoexec/ppm_decoder.hpp>
#include <dacoexec/result.hpp>
#include <filesystem>
#include <fstream>
#include <ios>
#include <istream>
#include <iterator>
#include <optional>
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
  payload::suffix_cursor cursor;
  using interval = dacoexec::detail::arithmetic::interval_result;
  auto const find_b = [&]() -> interval {
    return cursor.advance(suffixes, payload::method::c, 0, [](auto const &values) -> interval {
      return dacoexec::result<std::optional<std::uint8_t>>::success(values.for_symbol('B').symbol_);
    });
  };
  auto const escaped = find_b();
  REQUIRE(escaped.value_if());
  CHECK_FALSE(*escaped.value_if());
  auto const found = find_b();
  REQUIRE(found.value_if());
  CHECK(*found.value_if() == 'B');
  constexpr std::uint64_t position = 128;
  auto const descend = [&]() -> interval {
    return cursor.advance(suffixes, payload::method::c, position, [](auto const &values) -> interval {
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

auto full_candidate(std::span<std::byte const> plain) -> bytes
{
  payload::candidate encoded;
  constexpr auto maximum_shifts = 8U;
  REQUIRE(
    encoded.pack(plain, (maximum_shifts * plain.size()) + dacoexec::detail::arithmetic::range_flush_bytes).has_value());
  return std::move(encoded.payload_);
}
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
  CHECK(dacoexec::test::valid_body<payload::packed_body>(full_candidate(plain), plain.size()) == plain);
}

TEST_CASE("DPP1 consumes a complete range stream without model bytes", "[ppm]")
{
  bytes plain;
  for (std::size_t i = 0; i < payload::alphabet; ++i) { plain.push_back(static_cast<std::byte>(i)); }
  auto wire = full_candidate(plain);
  payload::candidate candidate;
  REQUIRE(candidate.pack(plain, wire.size() + 1).has_value());
  CHECK(candidate.payload_ == wire);
  REQUIRE(candidate.pack(plain, wire.size() - 1).has_value());
  CHECK(std::ranges::equal(candidate.payload_, std::span(wire).first(wire.size() - 1)));
  CHECK(dacoexec::test::valid_body<payload::packed_body>(wire, plain.size()) == plain);
  auto const reject = [&](std::span<std::byte const> input) -> void {
    CHECK(dacoexec::test::invalid_body<payload::packed_body>(input, plain.size()));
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

  auto encode(std::uint32_t start, std::uint32_t count, std::uint32_t total) -> dacoexec::result<void>
  {
    static_cast<void>(cumulative(total));
    decode(start, count, total);
    return dacoexec::result<void>::success();
  }
};
}// namespace

TEST_CASE("DPP1 matches the independent map model at every interval and escape depth", "[ppm]")
{
  // On the first Z, AB excludes X, B excludes Y and order zero escapes to -1.
  constexpr std::string_view plain = "ABXCBYABZABYABXABZABXCBYABZABYABXABZABXCBYABZABYABXABZ";
  trace forward;
  trace inverse;
  payload::suffix_output<payload::pair_history> encoder;
  payload::suffix_model<payload::pair_history> decoder;
  bytes working(encoder.bytes(plain.size()));
  bytes reading(decoder.bytes(plain.size()));
  constexpr auto kind = dacoexec::detail::codec::native_kind::compressed;
  for (auto value : plain) {
    auto const symbol = static_cast<std::uint8_t>(value);
    REQUIRE(encoder.encode(symbol, forward, working, plain.size(), kind).has_value());
    for (;;) {
      auto const step = decoder.advance(reading,
        plain.size(),
        kind,
        0,
        [&](payload::distribution const &values) -> dacoexec::detail::arithmetic::interval_result {
          auto const interval = values.for_slot(inverse.cumulative(values.total()));
          inverse.decode(interval.cumulative_, interval.frequency_, interval.total_);
          return dacoexec::detail::arithmetic::interval_result::success(interval.symbol_);
        });
      REQUIRE(step.value_if());
      if (*step.value_if()) {
        CHECK(*step.value_if() == symbol);
        break;
      }
    }
  }
  CHECK((forward.input_ >> std::ws).eof());
  CHECK((inverse.input_ >> std::ws).eof());
  auto const archive = fixture("escape.dpp");
  CHECK(dacoexec::test::encode_bytes<ppm::encode_options>(plain) == archive);
  CHECK(std::ranges::equal(dacoexec::test::valid_archive<ppm::decoder>(archive), std::as_bytes(std::span(plain))));
}

TEST_CASE("DPP1 selects RAW on ties and accepts expanded compressed frames", "[ppm][archive]")
{
  constexpr std::size_t tie_size = 6;
  bytes const tie(tie_size, byte_a);
  CHECK(full_candidate(tie).size() == tie.size());
  CHECK(dacoexec::test::encode_bytes<ppm::encode_options>(tie) == fixture("tie.dpp"));
  auto const expanded = fixture("expanded.dpp");
  CHECK(dacoexec::test::valid_archive<ppm::decoder>(expanded, { .max_frame_size_ = tie_size }) == bytes{ byte_a });
  auto const header = std::span(expanded).first(contract::archive_header + contract::frame_header);
  CHECK(dacoexec::test::archive_error<ppm::decoder>(header, { .max_frame_size_ = tie_size - 1 })
        == dacoexec::errc::output_limit_exceeded);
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
    auto const rejected = dacoexec::test::read_archive<ppm::decoder>(archive, sink, {});
    REQUIRE(rejected.error_if());
    CHECK(rejected.error_if()->code_ == dacoexec::errc::invalid_payload);
    CHECK(sink.data_ == bytes(sample_size, byte_a));
  }
}

TEST_CASE("DPP1 follows the archive contract", "[ppm][archive]")
{
  contract::known_archives const known{ .empty_ = fixture("empty.dpp"),
    .raw_ = fixture("raw.dpp"),
    .compressed_ = fixture("repeat.dpp"),
    .plain_ = bytes(sample_size, byte_a) };
  dacoexec::test::check_native_contract<ppm::decoder>(known);
  dacoexec::test::check_native_writer<ppm::decoder, ppm::encode_options>(known);
}

TEST_CASE("DPP1 resets the model at full block boundaries", "[ppm][archive]")
{
  for (auto size : { contract::default_block, contract::max_block }) {
    bytes const plain(size + 1, byte_a);
    contract::span_sink encoded;
    auto const stats = dacoexec::test::encode_checked(plain, encoded, ppm::encode_options{ .block_size_ = size });
    CHECK(stats.frames_ == 2);
    CHECK(stats.input_bytes_ == plain.size());
    CHECK(stats.output_bytes_ == encoded.data_.size());
    REQUIRE(encoded.data_.size() > (2 * contract::frame_header) + 1);
    auto const last = encoded.data_.size() - (2 * contract::frame_header) - 1;
    CHECK(encoded.data_.at(last) == std::byte{ 0 });
    CHECK(dacoexec::test::valid_archive<ppm::decoder>(encoded.data_) == plain);
  }
}
