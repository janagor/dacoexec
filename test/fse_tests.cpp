#include "error_test_utils.hpp"
#include <algorithm>
#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers.hpp>
#include <cstddef>
#include <dacoexec/detail/fse/counts.hpp>
#include <dacoexec/detail/fse/payload.hpp>
#include <dacoexec/detail/fse/table.hpp>
#include <dacoexec/detail/model/frequency.hpp>
#include <dacoexec/error.hpp>
#include <filesystem>
#include <fstream>
#include <ios>
#include <iterator>
#include <span>
#include <string>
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
    bytes header;
    payload::write_counts(header, freq);
    CHECK(header.size() + stream.size() == block.size());
    CHECK(std::ranges::equal(header, std::span(block).first(header.size())));
    auto const symbols = payload::spread(freq);
    REQUIRE(symbols.size() == 1U << log);
    auto limit = symbols.size();
    for (std::size_t index = 0; index < freq.counts_.size(); ++index) {
      if (freq.counts_.at(index) == -1) { CHECK(symbols.at(--limit) == static_cast<std::byte>(index)); }
    }
    CHECK(limit < symbols.size());
    for (std::size_t end = 0; end < header.size(); ++end) {
      auto short_input = std::span(block).first(end);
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
  constexpr std::byte continuation{ 0xfc };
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
