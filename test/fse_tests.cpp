#include "error_test_utils.hpp"
#include <algorithm>
#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers.hpp>
#include <cstddef>
#include <dacoexec/detail/fse/counts.hpp>
#include <dacoexec/detail/fse/table.hpp>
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
