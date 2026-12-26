#include "error_test_utils.hpp"
#include <algorithm>
#include <array>
#include <catch2/catch_message.hpp>
#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers.hpp>
#include <cstddef>
#include <cstdint>
#include <dacoexec/detail/ans/rans/codec.hpp>
#include <dacoexec/detail/ans/rans/reader.hpp>
#include <dacoexec/detail/ans/rans/writer.hpp>
#include <dacoexec/detail/model/frequency_model.hpp>
#include <dacoexec/error.hpp>
#include <span>
#include <vector>

// Explicit wire constants and independent test distributions.
// NOLINTBEGIN(cppcoreguidelines-avoid-magic-numbers,readability-magic-numbers)
namespace {
namespace rans = dacoexec::detail::ans::rans;
using byte_model = dacoexec::detail::model::frequency_model<256>;

// Determine emission by trying the unbounded forward mapping. Keep every
// intermediate state observable by checking the payload of each suffix.
void check_trace(std::span<std::byte const> input, unsigned precision)
{
  auto const total = 1U << precision;
  byte_model const model({ total - 1, 1 }, precision);
  std::array<std::uint64_t, 4> states{};
  states.fill(8388608);
  std::vector<std::byte> stack;
  auto index = input.size();
  for (;;) {
    std::vector<std::byte> expected;
    for (std::size_t lane = 0; lane < 4; ++lane) {
      auto state = states.at((index + lane) % 4);
      for (int octet = 0; octet < 4; ++octet) {
        expected.push_back(static_cast<std::byte>(state % 256));
        state /= 256;
      }
    }
    expected.insert(expected.end(), stack.rbegin(), stack.rend());
    CAPTURE(index, precision);
    auto const suffix = input.subspan(index);
    REQUIRE(rans::encode_block<4>(suffix, model) == expected);
    REQUIRE(std::ranges::equal(rans::decode_block<4>(expected, model, suffix.size(), input.size()), suffix));
    if (index == 0) { break; }
    --index;
    auto &state = states.at(index % 4);
    bool const rare = input.subspan(index).front() == std::byte{ 1 };
    auto const frequency = rare ? 1U : total - 1;
    auto const start = rare ? total - 1 : 0U;
    auto const next = [&]() -> std::uint64_t { return (state / frequency * total) + start + (state % frequency); };
    while (next() >= 2147483648ULL) {
      stack.push_back(static_cast<std::byte>(state % 256));
      state /= 256;
    }
    state = next();
  }
}
}// namespace

TEST_CASE("Four rANS lanes follow an independent scalar trace at every step", "[ans][rans4]")
{
  for (auto precision : { 1U, 12U, 16U }) {
    std::vector<std::byte> input(513);
    for (std::size_t i = 0; i < input.size(); ++i) {
      if (i % 23 == 0 || i < 17) { input.at(i) = std::byte{ 1 }; }
    }
    check_trace(std::span{ input }.first(17), precision);
    check_trace(input, precision);
  }
}

TEST_CASE("Four rANS lanes reject damaged initial, unused and terminal states", "[ans][rans4]")
{
  byte_model const model({ 4096 });
  auto const invalid = dacoexec::test::error_is(dacoexec::errc::invalid_payload);
  for (std::size_t count = 0; count <= 4; ++count) {
    auto const payload = rans::encode_block<4>(std::vector<std::byte>(count), model);
    REQUIRE(payload.size() == 16);
    for (std::size_t lane = 0; lane < 4; ++lane) {
      auto damaged = payload;
      damaged.at((4 * lane) + 2) = std::byte{ 0 };
      REQUIRE_THROWS_MATCHES((rans::decode_block<4>(damaged, model, count, count)), dacoexec::exception, invalid);
      damaged.at((4 * lane) + 3) = std::byte{ 128 };
      REQUIRE_THROWS_MATCHES((rans::decode_block<4>(damaged, model, count, count)), dacoexec::exception, invalid);
      // L+1 lies inside the interval but cannot terminate at L for this model.
      damaged = payload;
      damaged.at(4 * lane) = std::byte{ 1 };
      REQUIRE_THROWS_MATCHES((rans::decode_block<4>(damaged, model, count, count)), dacoexec::exception, invalid);
    }
  }
}

TEST_CASE("Four rANS lanes require an exact renormalization stream", "[ans][rans4]")
{
  byte_model const model({ 4095, 1 });
  std::vector<std::byte> input(17, std::byte{ 1 });
  auto payload = rans::encode_block<4>(input, model);
  REQUIRE(payload.size() > 16);
  REQUIRE_THROWS_MATCHES((rans::decode_block<4>(payload, model, input.size(), input.size() - 1)),
    dacoexec::exception,
    dacoexec::test::error_is(dacoexec::errc::output_limit_exceeded));
  auto const invalid = dacoexec::test::error_is(dacoexec::errc::invalid_payload);
  for (std::size_t size = 0; size < payload.size(); ++size) {
    REQUIRE_THROWS_MATCHES((rans::decode_block<4>(std::span{ payload }.first(size), model, input.size(), input.size())),
      dacoexec::exception,
      invalid);
  }
  payload.push_back(std::byte{ 0 });
  REQUIRE_THROWS_MATCHES(
    (rans::decode_block<4>(payload, model, input.size(), input.size())), dacoexec::exception, invalid);
}

TEST_CASE("rANS readers resume after every byte for all precisions", "[ans][rans4]")
{
  namespace model = dacoexec::detail::model;
  for (auto lanes : { 1U, 4U }) {
    for (auto precision = 1U; precision <= 16U; ++precision) {
      std::vector<std::byte> input(513);
      for (std::size_t i = 0; i < input.size(); i += 3) { input.at(i) = std::byte{ 1 }; }
      byte_model const source({ (1U << precision) - 1, 1 }, precision);
      model::entropy_table table{ source.frequencies(), source.cumulative(), precision };
      auto const payload = lanes == 1 ? rans::encode_block(input, source) : rans::encode_block<4>(input, source);
      std::vector<std::byte> packed;
      auto const write = [&](std::size_t capacity) {
        return lanes == 1 ? rans::write<1>(input, table, packed, capacity)
                          : rans::write<4>(input, table, packed, capacity);
      };
      auto const fits = write(payload.size() + 1);
      REQUIRE(fits.value_if());
      REQUIRE(*fits.value_if());
      CHECK(packed == payload);
      auto const tie = write(payload.size());
      REQUIRE(tie.value_if());
      CHECK_FALSE(*tie.value_if());
      CHECK(packed.size() <= payload.size());
      auto data = std::span<std::byte const>(payload);
      auto const prefix = lanes * rans::state_bytes;
      rans::reader decoder;
      REQUIRE(decoder.start(data.first(prefix), input.size(), 0).has_value());
      data = data.subspan(prefix);
      for (std::size_t i = 0; i < input.size(); ++i) {
        REQUIRE(decoder.select(i, table) == input.at(i));
        while (decoder.needs_byte()) {
          REQUIRE_FALSE(data.empty());
          decoder.feed(data.front());
          data = data.subspan(1);
        }
      }
      CHECK(data.empty());
      CHECK(decoder.finish(0).has_value());
    }
  }
}

// NOLINTEND(cppcoreguidelines-avoid-magic-numbers,readability-magic-numbers)
