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
#include <dacoexec/decoder.hpp>
#include <dacoexec/detail/codec/native_fields.hpp>
#include <dacoexec/detail/fse/count_reader.hpp>
#include <dacoexec/detail/fse/counts.hpp>
#include <dacoexec/detail/fse/input_frame.hpp>
#include <dacoexec/detail/fse/normalize.hpp>
#include <dacoexec/detail/fse/output_table.hpp>
#include <dacoexec/detail/fse/pack.hpp>
#include <dacoexec/detail/fse/reverse.hpp>
#include <dacoexec/detail/fse/table.hpp>
#include <dacoexec/detail/model/alphabet.hpp>
#include <dacoexec/errc.hpp>
#include <dacoexec/fse.hpp>
#include <dacoexec/fse_decoder.hpp>
#include <dacoexec/result.hpp>
#include <filesystem>
#include <fstream>
#include <ios>
#include <iterator>
#include <limits>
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

    payload::distribution parsed;
    constexpr std::uint64_t origin = 1ULL << 54U;
    auto cursor = origin;
    auto const count = payload::parse_counts(block, parsed, cursor);
    REQUIRE(count.value_if());
    auto const &freq = parsed;
    REQUIRE(freq.log_ == log);
    CHECK(cursor == origin + (payload::octet * (*count.value_if())));
    bytes header;
    payload::bit_writer writer(header);
    REQUIRE(payload::write_counts(writer, freq).has_value());
    bytes limited;
    payload::bit_writer short_writer(limited, header.size() - 1);
    REQUIRE(payload::write_counts(short_writer, freq).has_value());
    REQUIRE(short_writer.full());
    CHECK(std::ranges::equal(limited, std::span(block).first(header.size() - 1)));
    CHECK(header.size() == *count.value_if());
    CHECK(std::ranges::equal(header, std::span(block).first(header.size())));
    bytes symbols(freq.size());
    REQUIRE(payload::spread_into(freq, symbols, origin).has_value());
    payload::transitions bounded;
    REQUIRE(bounded.build(freq, origin).has_value());
    for (std::size_t i = 0; i < symbols.size(); ++i) {
      auto const active = bounded.rows_.at(i);
      CHECK(active.base_ + (1U << active.bits_) <= symbols.size());
      CHECK(active.symbol_ == symbols.at(i));
      CHECK(active.initial_
            == (std::ranges::find(symbols, symbols.at(i)) == symbols.begin() + static_cast<std::ptrdiff_t>(i)));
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
              dacoexec::errc::invalid_payload, dacoexec::field::normalized_counts, origin + (payload::octet * end) });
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
    payload::distribution freq;
    std::uint64_t cursor = 0;
    auto const parsed = payload::parse_counts(input, freq, cursor);
    REQUIRE(parsed.error_if());
    CHECK(parsed.error_if()->code_ == dacoexec::errc::invalid_payload);
  }
  constexpr int size = 1U << payload::min_log;
  for (auto count : { -2, 0, 2, size }) {
    payload::distribution const freq{ .log_ = payload::min_log, .counts_ = { size - 1, count } };
    CHECK_FALSE(payload::spread_into(freq, {}, 0).has_value());
  }
  payload::distribution const single{ .log_ = payload::min_log, .counts_ = { size } };
  CHECK_FALSE(payload::spread_into(single, {}, 0).has_value());
  bytes header;
  payload::bit_writer writer(header);
  auto const invalid = payload::write_counts(writer, single);
  REQUIRE(invalid.error_if());
  CHECK(
    *invalid.error_if() == dacoexec::failure{ dacoexec::errc::invalid_argument, dacoexec::field::normalized_counts });
  CHECK(header.empty());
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

auto complete_payload(std::span<std::byte const> plain) -> bytes
{
  payload::candidate frame;
  constexpr std::size_t max_header = 417;
  auto const limit = max_header + ((payload::encoder_log * plain.size()) / payload::octet) + 1;
  REQUIRE(frame.pack(plain, limit).has_value());
  return std::move(frame.payload_);
}

void reject(bytes const &body, std::size_t size = sample_size)
{ CHECK(dacoexec::test::invalid_body<payload::packed_body>(body, size)); }
}// namespace

TEST_CASE("FSE accepts odd and even standalone blocks across all logs", "[fse]")
{
  for (unsigned log = payload::min_log; log <= payload::max_log; ++log) {
    auto const plain = sample(log);
    auto const body = fixture("log" + std::to_string(log) + ".body");
    CHECK(dacoexec::test::valid_body<payload::packed_body>(body, plain.size()) == plain);
    CHECK(dacoexec::test::valid_body<payload::packed_body>(complete_payload(plain), plain.size()) == plain);
    reject(body, plain.size() - 1);
    reject(body, plain.size() + 1);
  }
  auto const expected = fixture("binary.dfe");
  CHECK(std::ranges::equal(
    complete_payload(binary()), std::span(expected).subspan(body_offset, expected.size() - body_offset - end_size)));
  for (std::size_t size = 3; size < sample_size; ++size) {
    auto const plain = binary(size);
    CHECK(dacoexec::test::valid_body<payload::packed_body>(complete_payload(plain), size) == plain);
  }
}

TEST_CASE("FSE requires two complete states, their initial rows and exact exhaustion", "[fse]")
{
  auto const body = complete_payload(binary());
  payload::distribution freq;
  std::uint64_t cursor = 0;
  auto const parsed = payload::parse_counts(body, freq, cursor);
  REQUIRE(parsed.value_if());
  auto const header = *parsed.value_if();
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
  CHECK(complete_payload(binary(tie)).size() == tie);
  bytes all;
  for (unsigned index = 0; index < dacoexec::detail::model::alphabet_size; ++index) {
    all.push_back(static_cast<std::byte>(index));
  }
  for (auto const &plain : { bytes(sample_size, std::byte{ 1 }), binary(tie), all }) {
    auto const wire = dacoexec::test::encode_bytes<fse::encode_options>(plain);
    CHECK(wire.at(contract::archive_header) == std::byte{});
    CHECK(dacoexec::test::valid_archive<fse::decoder>(wire) == plain);
  }
  auto const larger = fixture("expanded.dfe");
  CHECK(dacoexec::test::valid_archive<fse::decoder>(larger) == binary(4));
  CHECK(dacoexec::test::archive_error<fse::decoder>(larger, { .max_frame_size_ = 4 })
        == dacoexec::errc::output_limit_exceeded);
  auto const tiny = binary(3);
  auto const expanded = complete_payload(tiny);
  REQUIRE(expanded.size() > tiny.size());
  CHECK(dacoexec::test::valid_body<payload::packed_body>(expanded, tiny.size()) == tiny);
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
    auto const rejected = dacoexec::test::read_archive<fse::decoder>(archive, sink, {});
    REQUIRE(rejected.error_if());
    CHECK(rejected.error_if()->code_ == dacoexec::errc::invalid_payload);
    CHECK(sink.data_ == binary());
  }
}

TEST_CASE("DFE1 follows the archive contract", "[fse][archive]")
{
  contract::known_archives const known{
    .empty_ = fixture("empty.dfe"), .raw_ = fixture("raw.dfe"), .compressed_ = fixture("binary.dfe"), .plain_ = binary()
  };
  dacoexec::test::check_native_contract<fse::decoder>(known);
  dacoexec::test::check_native_writer<fse::decoder, fse::encode_options>(known);
}

TEST_CASE("DFE1 resets the model at full block boundaries", "[fse][archive]")
{
  for (auto size : { contract::default_block, contract::max_block }) {
    auto const plain = binary(size + 1);
    contract::span_sink encoded;
    auto const stats = dacoexec::test::encode_checked(plain, encoded, fse::encode_options{ .block_size_ = size });
    CHECK(stats.frames_ == 2);
    CHECK(stats.input_bytes_ == plain.size());
    CHECK(stats.output_bytes_ == encoded.data_.size());
    REQUIRE(encoded.data_.size() > (2 * contract::frame_header) + 1);
    auto const last = encoded.data_.size() - (2 * contract::frame_header) - 1;
    CHECK(encoded.data_.at(last) == std::byte{ 0 });
    CHECK(dacoexec::test::valid_archive<fse::decoder>(encoded.data_) == plain);
  }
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
  CHECK(logical == start + (2 * octet) - (2ULL * width));
  auto const even = reverse.pop(stream, width, logical);
  REQUIRE(even.value_if());
  CHECK(*even.value_if() == first);
  CHECK(reverse.offset() == start + width);
  CHECK_FALSE(reverse.finish().has_value());
  auto const odd = reverse.pop(stream, width, logical);
  REQUIRE(odd.value_if());
  CHECK(*odd.value_if() == second);
  CHECK(reverse.offset() == start);
  CHECK(logical == start + (2 * octet));
  CHECK(reverse.finish().has_value());
  auto const missing = reverse.pop(stream, 1, logical);
  REQUIRE(missing.error_if());
  CHECK(
    *missing.error_if() == dacoexec::failure{ dacoexec::errc::invalid_payload, dacoexec::field::entropy_state, start });
}

TEST_CASE("DFE1 separates physical input from logical reverse progress", "[fse][archive]")
{
  using dacoexec::step_status;
  auto const wire = fixture("binary.dfe");
  auto const frame = std::span(wire).first(wire.size() - end_size);
  constexpr auto all = std::numeric_limits<dacoexec::work_quota>::max();
  constexpr auto counts = 3 * payload::octet;
  constexpr auto marker_and_padding = 6;
  constexpr auto initial_bits =
    (body_offset * payload::octet) + counts + marker_and_padding + (payload::lanes * payload::encoder_log);

  fse::decoder decoder;
  bytes scratch(fse::decoder::workspace_size(sample_size));
  bytes output(sample_size);
  REQUIRE(decoder.reset({ sample_size, sample_size }, scratch).has_value());
  auto const copied = decoder.step(frame, false, output, 3);
  REQUIRE(copied.value_if());
  REQUIRE(*copied.value_if() == step_status::yielded);
  CHECK(decoder.progress().input_bytes_ == frame.size());
  CHECK(decoder.progress().bit_offset_ == body_offset * payload::octet);

  auto const initialized = decoder.step({}, false, output, 1);
  REQUIRE(initialized.value_if());
  REQUIRE(*initialized.value_if() == step_status::yielded);
  CHECK(decoder.progress().bit_offset_ == initial_bits);
  CHECK(decoder.progress().decoded_bytes_ == 0);
  auto const first = decoder.step({}, false, output, 1);
  REQUIRE(first.value_if());
  REQUIRE(*first.value_if() == step_status::yielded);
  CHECK(decoder.progress().bit_offset_ == initial_bits + 1);
  CHECK(decoder.progress().decoded_bytes_ == 1);
  CHECK(decoder.progress().verified_bytes_ == 0);
  CHECK(decoder.progress().delivered_bytes_ == 0);

  auto const drained = decoder.step({}, false, output, all);
  REQUIRE(drained.value_if());
  REQUIRE(*drained.value_if() == step_status::need_input);
  CHECK(decoder.progress().bit_offset_ == frame.size() * payload::octet);
  CHECK(decoder.progress().verified_bytes_ == sample_size);
  CHECK(decoder.progress().written_ == sample_size);
  CHECK(output == binary());
  auto const finished = decoder.step(std::span(wire).last(end_size), true, output, all);
  REQUIRE(finished.value_if());
  CHECK(*finished.value_if() == step_status::done);
  CHECK(decoder.progress().delivered_bytes_ == sample_size);
  CHECK(decoder.progress().written_ == 0);

  REQUIRE(decoder.reset({ sample_size, sample_size }, scratch).has_value());
  auto const partial = frame.first(frame.size() - 1);
  auto const waiting = decoder.step(partial, false, output, all);
  REQUIRE(waiting.value_if());
  REQUIRE(*waiting.value_if() == step_status::need_input);
  auto const truncated = decoder.step({}, true, output, all);
  REQUIRE(truncated.error_if());
  CHECK(
    *truncated.error_if()
    == dacoexec::failure{ dacoexec::errc::truncated_archive, dacoexec::field::body, partial.size() * payload::octet });
  CHECK(decoder.progress().decoded_bytes_ == 0);
}

TEST_CASE("FSE normalization preserves support and gives tied remainders to lower symbols", "[fse]")
{
  payload::distribution freq;
  for (auto const &raw : { bytes{}, binary(2), bytes(sample_size, std::byte{ 1 }) }) {
    auto const status = payload::normalize_block(raw, freq);
    REQUIRE(status.value_if());
    CHECK_FALSE(*status.value_if());
  }
  for (unsigned log = payload::min_log; log <= payload::max_log; ++log) {
    auto const plain = sample(log);
    auto const status = payload::normalize_block(plain, freq);
    REQUIRE(status.value_if());
    REQUIRE(*status.value_if());
    REQUIRE(freq.valid());
    // Independent direct multiplication and stable ranking for these small frames.
    std::array<std::size_t, dacoexec::detail::model::alphabet_size> histogram{};
    for (auto byte : plain) { ++histogram.at(std::to_integer<unsigned>(byte)); }
    std::vector<std::size_t> active;
    for (std::size_t i = 0; i < histogram.size(); ++i) {
      if (histogram.at(i) != 0) { active.push_back(i); }
    }
    auto const slots = freq.size() - active.size();
    std::ranges::stable_sort(active, [&](auto lhs, auto rhs) -> bool {
      return (histogram.at(lhs) * slots) % plain.size() > (histogram.at(rhs) * slots) % plain.size();
    });
    auto remaining = slots;
    decltype(freq.counts_) expected{};
    for (auto index : active) {
      auto const share = histogram.at(index) * slots / plain.size();
      expected.at(index) = 1 + static_cast<int>(share);
      remaining -= share;
    }
    for (auto index : std::span(active).first(remaining)) { ++expected.at(index); }
    CHECK(freq.counts_ == expected);
  }
  bytes const tied{ std::byte{ 2 }, std::byte{ 1 }, std::byte{ 0 } };
  REQUIRE(payload::normalize_block(tied, freq).has_value());
  constexpr auto share = static_cast<int>(1U << payload::encoder_log) / 3;
  CHECK(freq.counts_.at(0) == share + 1);
  CHECK(freq.counts_.at(1) == share);
  CHECK(freq.counts_.at(2) == share);
  CHECK(freq.counts_.at(3) == 0);
}

TEST_CASE("FSE inverse rows preserve all log-10 states including low-probability symbols", "[fse]")
{
  auto const body = fixture("log10.body");
  payload::distribution freq;
  std::uint64_t cursor = 0;
  REQUIRE(payload::parse_counts(body, freq, cursor).has_value());
  payload::encoder_table encoder;
  payload::transitions decoder;
  REQUIRE(encoder.build(freq).has_value());
  REQUIRE(decoder.build(freq, 0).has_value());
  for (auto symbol : { std::byte{ 0 }, std::byte{ 1 }, std::byte{ 0xff } }) {
    bytes bits;
    payload::bit_writer writer(bits);
    auto const first = encoder.encode(0, symbol, writer);
    REQUIRE(first.value_if());
    auto const initial = decoder.rows_.at(*first.value_if() - freq.size());
    CHECK(initial.initial_);
    CHECK(initial.symbol_ == symbol);
    REQUIRE_FALSE(encoder.encode(1, symbol, writer).has_value());
    REQUIRE_FALSE(encoder.encode(2 * freq.size(), symbol, writer).has_value());
    for (unsigned state = freq.size(); state < 2 * freq.size(); ++state) {
      bits.clear();
      auto const next = encoder.encode(state, symbol, writer);
      REQUIRE(next.value_if());
      writer.finish();
      auto const row = decoder.rows_.at(*next.value_if() - freq.size());
      CHECK(row.symbol_ == symbol);
      auto const low = payload::read_field(0, bits, row.bits_);
      REQUIRE(low.has_value());
      CHECK(row.base_ + low.value_or(freq.size()) + freq.size() == state);
    }
  }
  freq.log_ = payload::min_log;
  CHECK_FALSE(encoder.build(freq).has_value());
}

TEST_CASE("FSE candidate prefixes agree at every capacity, including the RAW tie", "[fse]")
{
  using kind = dacoexec::detail::codec::native_kind;
  payload::candidate frame;
  constexpr std::size_t tie = 7;
  for (auto size : { std::size_t{ 3 }, tie, tie + 1, sample_size - 1, sample_size }) {
    auto const plain = binary(size);
    auto const full = complete_payload(plain);
    for (std::size_t capacity = 0; capacity <= full.size(); ++capacity) {
      REQUIRE(frame.pack(plain, capacity).has_value());
      CHECK(std::ranges::equal(frame.payload_, std::span(full).first(capacity)));
    }
    auto const selected = frame.build(plain);
    REQUIRE(selected.value_if());
    CHECK(*selected.value_if() == (full.size() < size ? kind::compressed : kind::raw));
  }
  auto const singleton = frame.build(bytes(sample_size, std::byte{ 1 }));
  REQUIRE(singleton.value_if());
  CHECK(*singleton.value_if() == kind::raw);
  CHECK(frame.payload_.empty());
  CHECK_FALSE(frame.build({}).has_value());
}
