#include "support/native_body.hpp"
#include <algorithm>
#include <array>
#include <catch2/catch_test_macros.hpp>
#include <cstddef>
#include <cstdint>
#include <dacoexec/detail/arithmetic/range/candidate.hpp>
#include <dacoexec/detail/arithmetic/range/input_frame.hpp>
#include <dacoexec/detail/arithmetic/range/writer.hpp>
#include <dacoexec/detail/codec/native_fields.hpp>
#include <dacoexec/detail/context_range/input_frame.hpp>
#include <dacoexec/detail/context_range/pack.hpp>
#include <dacoexec/detail/model/contexts.hpp>
#include <dacoexec/detail/ppm/distribution.hpp>
#include <dacoexec/detail/ppm/input_frame.hpp>
#include <dacoexec/detail/ppm3/input_frame.hpp>
#include <dacoexec/detail/ppm3/pack.hpp>
#include <dacoexec/detail/ppm3/triples.hpp>
#include <dacoexec/errc.hpp>
#include <dacoexec/result.hpp>
#include <map>
#include <random>
#include <set>
#include <span>
#include <string_view>
#include <vector>

namespace {
namespace engine = dacoexec::detail::arithmetic;
namespace context = dacoexec::detail::context_range;
constexpr unsigned alphabet = 256;
constexpr unsigned threshold = 32768;
constexpr unsigned run_length = 33000;
constexpr unsigned triple_limit = 16384;
using symbol = std::uint8_t;
using history = std::vector<symbol>;

struct interval
{
  std::uint32_t low_;
  std::uint32_t weight_;
  std::uint32_t total_;
  auto operator==(interval const &) const -> bool = default;
};

struct trace
{
  std::vector<interval> parts_;
  std::size_t cursor_ = 0;

  void record(std::uint32_t low, std::uint32_t weight, std::uint32_t total)
  { parts_.push_back({ .low_ = low, .weight_ = weight, .total_ = total }); }

  [[nodiscard]] auto cumulative(std::uint32_t total) const -> std::uint32_t
  {
    auto const &part = parts_.at(cursor_);
    REQUIRE(part.total_ == total);
    return part.low_ + part.weight_ - 1;
  }

  void decode(std::uint32_t low, std::uint32_t weight, std::uint32_t total)
  { REQUIRE(parts_.at(cursor_++) == interval{ low, weight, total }); }
};

struct checked_trace : trace
{
  auto encode(std::uint32_t low, std::uint32_t weight, std::uint32_t total) -> dacoexec::result<void>
  {
    trace::record(low, weight, total);
    return dacoexec::result<void>::success();
  }
};

template<dacoexec::detail::ppm::method policy> void check_trace(history const &input, trace const &expected)
{
  using tag = dacoexec::detail::codec::native_kind;
  constexpr auto profile = policy == dacoexec::detail::ppm::method::c ? tag::compressed : tag::alternate;
  checked_trace encoded;
  dacoexec::detail::ppm3::output_model encoder;
  std::vector<std::byte> workspace(encoder.bytes(input.size()));
  for (auto value : input) { REQUIRE(encoder.encode(value, encoded, workspace, input.size(), profile).has_value()); }
  REQUIRE(encoded.parts_ == expected.parts_);
  dacoexec::detail::ppm::suffix_model<dacoexec::detail::ppm3::triples> decoder;
  auto source = expected;
  for (auto value : input) {
    for (;;) {
      auto const symbol_step = decoder.advance(workspace,
        input.size(),
        profile,
        0,
        [&](dacoexec::detail::ppm::distribution const &values) -> engine::interval_result {
          auto const part = values.for_slot(source.cumulative(values.total()));
          source.decode(part.cumulative_, part.frequency_, part.total_);
          return engine::interval_result::success(part.symbol_);
        });
      REQUIRE(symbol_step.value_if());
      if (*symbol_step.value_if()) {
        REQUIRE(*symbol_step.value_if() == value);
        break;
      }
    }
  }
  CHECK(source.cursor_ == source.parts_.size());
  auto const plain = std::as_bytes(std::span(input));
  engine::range_writer reference;
  for (auto const &part : expected.parts_) {
    REQUIRE(reference.encode(part.low_, part.weight_, part.total_).has_value());
  }
  std::vector<std::byte> payload;
  REQUIRE(reference.finish(payload).has_value());
  engine::range_candidate<dacoexec::detail::ppm3::output_model, profile> candidate;
  REQUIRE(candidate.pack(plain, payload.size() + 1).has_value());
  CHECK(candidate.payload_ == payload);
  REQUIRE(candidate.pack(plain, payload.size() - 1).has_value());
  CHECK(std::ranges::equal(candidate.payload_, std::span(payload).first(payload.size() - 1)));
  std::vector<std::byte> restored(plain.size());
  auto const unpack = [&]() -> dacoexec::result<void> {
    return dacoexec::test::unpack_body<dacoexec::detail::ppm3::packed_body>(payload, restored, profile);
  };
  REQUIRE(unpack().has_value());
  CHECK(std::ranges::equal(restored, plain));
  payload.push_back(std::byte{});
  CHECK_FALSE(unpack().has_value());
  payload.resize(payload.size() - 2);
  CHECK_FALSE(unpack().has_value());
}

auto range_reference(history const &input, std::size_t order) -> trace
{
  std::map<history, std::map<symbol, unsigned>> extra;
  history key;
  trace result;
  for (auto value : input) {
    auto &counts = extra[key];
    std::uint32_t low = value;
    std::uint32_t total = alphabet;
    for (auto const &[byte, count] : counts) {
      if (byte < value) { low += count; }
      total += count;
    }
    result.record(low, 1 + counts[value], total);
    ++counts[value];
    if (total == threshold) {
      for (auto &entry : counts) { entry.second /= 2; }
    }
    key.push_back(value);
    if (key.size() > order) { key.erase(key.begin()); }
  }
  return result;
}
}// namespace

TEST_CASE("DCR1 matches independent context intervals at startup and rescaling", "[models]")
{
  history input{ 0, 1, 2, 1, 0, 1, 2, 2, 1, 2, 0, alphabet - 1 };
  for (unsigned i = 0; i < run_length; ++i) { input.push_back(3); }
  for (unsigned i = 0; i < alphabet; ++i) { input.push_back(static_cast<symbol>(i)); }
  auto const plain = std::as_bytes(std::span(input));
  auto const check = [&]<unsigned order>() -> void {
    using tag = dacoexec::detail::codec::native_kind;
    constexpr auto kind = order == 1 ? tag::compressed : tag::alternate;
    context::output_model model;
    std::vector<std::byte> workspace(model.output_bytes(input.size(), kind));
    checked_trace recorded;
    for (auto value : input) { REQUIRE(model.encode(value, recorded, workspace, input.size(), kind).has_value()); }
    auto const expected = range_reference(input, order);
    REQUIRE(recorded.parts_ == expected.parts_);
    engine::range_writer reference;
    for (auto const &part : expected.parts_) {
      REQUIRE(reference.encode(part.low_, part.weight_, part.total_).has_value());
    }
    std::vector<std::byte> payload;
    REQUIRE(reference.finish(payload).has_value());
    engine::range_candidate<context::output_model, kind> candidate;
    REQUIRE(candidate.pack(plain, payload.size() + 1).has_value());
    CHECK(candidate.payload_ == payload);
    REQUIRE(candidate.pack(plain, payload.size() - 1).has_value());
    CHECK(std::ranges::equal(candidate.payload_, std::span(payload).first(payload.size() - 1)));
    std::vector<std::byte> restored(plain.size());
    auto const decode = [&]() -> dacoexec::result<void> {
      return dacoexec::test::unpack_body<context::packed_body>(payload, restored, kind);
    };
    REQUIRE(decode().has_value());
    CHECK(std::ranges::equal(plain, restored));
    payload.push_back(std::byte{});
    CHECK_FALSE(decode().has_value());
    payload.resize(payload.size() - 2);
    CHECK_FALSE(decode().has_value());
  };
  check.operator()<1>();
  check.operator()<2>();
}

namespace {
namespace ppm = dacoexec::detail::ppm;
namespace third = dacoexec::detail::ppm3;
using counts = std::map<symbol, unsigned>;

void learn(counts &row, symbol value)
{
  ++row[value];
  unsigned sum = 0;
  for (auto const &entry : row) { sum += entry.second; }
  if (sum > threshold) {
    for (auto &entry : row) { entry.second = (entry.second + 1) / 2; }
  }
}

auto ppm_reference(history const &input, bool doubled) -> trace
{
  std::map<history, counts> rows;
  std::size_t triples = 0;
  history key;
  trace result;
  for (auto value : input) {
    std::set<symbol> excluded;
    auto suffix = key;
    bool found = false;
    for (;;) {
      if (suffix.size() < 3 || triples < triple_limit || rows.contains(suffix)) {
        if (suffix.size() == 3 && !rows.contains(suffix)) { ++triples; }
        auto &row = rows[suffix];
        if (!found) {
          unsigned width = 0;
          unsigned low = 0;
          unsigned frequency = 0;
          unsigned escape = 0;
          for (auto const &[byte, count] : row) {
            if (!excluded.insert(byte).second) { continue; }
            auto const weight = doubled ? (2 * count) - 1 : count;
            ++escape;
            if (byte == value) {
              low = width;
              frequency = weight;
            }
            width += weight;
          }
          found = frequency != 0;
          if (found) {
            result.record(low, frequency, width + escape);
          } else if (escape != 0) {
            result.record(width, escape, width + escape);
          }
        }
        learn(row, value);
      }
      if (suffix.empty()) { break; }
      suffix.erase(suffix.begin());
    }
    if (!found) {
      unsigned low = value;
      for (auto byte : excluded) {
        if (byte < value) { --low; }
      }
      result.record(low, 1, alphabet - static_cast<unsigned>(excluded.size()));
    }
    key.push_back(value);
    if (key.size() > 3) { key.erase(key.begin()); }
  }
  return result;
}
}// namespace

TEST_CASE("DPC1 intervals agree through all escape depths and rescaling", "[models]")
{
  // The final ABCX escapes through all previously observed suffixes.
  constexpr std::string_view escapes = "ABCD0BCE00CF000GABCX";
  history input(escapes.begin(), escapes.end());
  for (unsigned i = 0; i < run_length; ++i) { input.push_back('X'); }
  for (unsigned i = 0; i < alphabet; ++i) { input.push_back(static_cast<symbol>(i)); }
  check_trace<ppm::method::c>(input, ppm_reference(input, false));
  check_trace<ppm::method::d>(input, ppm_reference(input, true));

  ppm::context full;
  for (unsigned i = 0; i < alphabet; ++i) { full.observe(static_cast<symbol>(i)); }
  std::array const suffixes{ &full };
  for (auto method : { ppm::method::c, ppm::method::d }) {
    ppm::suffix_cursor cursor;
    auto const escape = [&]() -> engine::interval_result {
      return cursor.advance(suffixes, method, 0, [](ppm::distribution const &values) -> engine::interval_result {
        return engine::interval_result::success(values.for_slot(values.total() - 1).symbol_);
      });
    };
    auto const first = escape();
    REQUIRE(first.value_if());
    REQUIRE_FALSE(*first.value_if());
    auto const second = escape();
    REQUIRE(second.error_if());
    CHECK(second.error_if()->code_ == dacoexec::errc::invalid_payload);
  }
}

TEST_CASE("DPC1 freezes only new triples at capacity", "[models]")
{
  constexpr unsigned seed = 28;
  constexpr std::size_t sample_size = 17000;
  constexpr std::size_t repeat = 128;
  std::mt19937 random(seed);
  history input(sample_size);
  for (auto &byte : input) { byte = static_cast<symbol>(random()); }
  auto const original = input;
  input.insert(input.end(), original.begin(), original.begin() + repeat);
  input.insert(input.end(), original.end() - repeat, original.end());
  third::output_model model;
  std::vector<std::byte> working(model.bytes(input.size()));
  checked_trace recorded;
  std::set<history> seen;
  history key;
  for (auto value : input) {
    if (key.size() == 3) {
      seen.insert(key);
      key.erase(key.begin());
    }
    key.push_back(value);
    REQUIRE(model.encode(value, recorded, working, input.size(), dacoexec::detail::codec::native_kind::compressed)
        .has_value());
    REQUIRE(model.extension_.count() == std::min(seen.size(), third::row_limit));
  }
  REQUIRE(seen.size() > third::row_limit);
  check_trace<ppm::method::c>(input, ppm_reference(input, false));
  check_trace<ppm::method::d>(input, ppm_reference(input, true));
}

TEST_CASE("Byte context storage covers every pair and forgets rows on frame reset", "[models]")
{
  using rows = dacoexec::detail::model::contexts<std::uint64_t>;
  constexpr std::size_t count = std::size_t{ alphabet } * alphabet;
  constexpr std::byte guard{ 0xff };
  std::vector<std::byte> bytes(rows::bytes(count) + 2, guard);
  auto const storage = std::span(bytes).subspan(1, bytes.size() - 2);
  for (unsigned pass = 0; pass < 2; ++pass) {
    rows table;
    for (unsigned i = 0; i < alphabet; ++i) {
      auto &single = table.single(storage, static_cast<symbol>(i));
      REQUIRE(single == 0);
      single = i + 1;
    }
    for (std::size_t key = 0; key < count; ++key) {
      auto &pair = table.pair(count, storage, static_cast<symbol>(key / alphabet), static_cast<symbol>(key));
      REQUIRE(pair == 0);
      pair = key + 1;
    }
    for (std::size_t end = count; end != 0; --end) {
      auto const key = end - 1;
      REQUIRE(table.pair(count, storage, static_cast<symbol>(key / alphabet), static_cast<symbol>(key)) == end);
    }
    for (unsigned i = 0; i < alphabet; ++i) { REQUIRE(table.single(storage, static_cast<symbol>(i)) == i + 1); }
    CHECK(bytes.front() == guard);
    CHECK(bytes.back() == guard);
  }
}

TEST_CASE("DPC1 retains the earliest triple rows after capacity and distinguishes every key bit", "[models]")
{
  third::triples trie;
  std::vector<std::byte> bytes(trie.bytes(triple_limit) + 1);
  auto const storage = std::span(bytes).subspan(1);
  constexpr auto mask = 0xffffffU;
  constexpr auto stride = 0x9e3779U;
  std::map<unsigned, std::uint32_t> expected;
  for (unsigned i = 0; i < triple_limit; ++i) {
    auto const key = (i * stride) & mask;
    auto *row = trie.current(triple_limit, storage, key);
    REQUIRE(row);
    REQUIRE(row->sum_ == 0);
    row->sum_ = i + 1;
    expected.emplace(key, i + 1);
  }
  CHECK(trie.count() == triple_limit);
  for (unsigned i = 0; i < alphabet; ++i) {
    CHECK_FALSE(trie.current(triple_limit, storage, ((triple_limit + i) * stride) & mask));
  }
  for (auto const &[key, count] : expected) {
    auto const *row = trie.current(triple_limit, storage, key);
    REQUIRE(row);
    CHECK(row->sum_ == count);
  }
}
