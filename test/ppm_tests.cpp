#include "error_test_utils.hpp"
#include <array>
#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers.hpp>
#include <cstddef>
#include <cstdint>
#include <dacoexec/detail/arithmetic/range/common.hpp>
#include <dacoexec/detail/ppm/model.hpp>
#include <dacoexec/detail/ppm/payload.hpp>
#include <dacoexec/error.hpp>
#include <span>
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
  CHECK_THROWS_MATCHES(payload::distribution(nullptr, excluded),
    dacoexec::exception,
    dacoexec::test::error_is(dacoexec::errc::invalid_payload));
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
  CHECK_THROWS_MATCHES(
    payload::walk(suffixes, [](auto const &values) -> auto { return values.for_slot(values.total() - 1).symbol_; }),
    dacoexec::exception,
    dacoexec::test::error_is(dacoexec::errc::invalid_payload));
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
  CHECK(payload::decode_payload(payload::encode_payload(plain), plain.size()) == plain);
}

TEST_CASE("DPP1 consumes a complete range stream without model bytes", "[ppm]")
{
  bytes plain;
  for (std::size_t i = 0; i < payload::alphabet; ++i) { plain.push_back(static_cast<std::byte>(i)); }
  auto wire = payload::encode_payload(plain);
  CHECK(payload::decode_payload(wire, plain.size()) == plain);
  auto const reject = [&](std::span<std::byte const> input) -> void {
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
