#ifndef DACOEXEC_TEST_LZ_CONTRACT_HPP
#define DACOEXEC_TEST_LZ_CONTRACT_HPP
#include "archive_schedules.hpp"
#include "lz_schedules.hpp"
#include <algorithm>
#include <catch2/catch_test_macros.hpp>
#include <cstddef>
#include <dacoexec/decoder.hpp>
#include <dacoexec/result.hpp>
#include <span>
#include <vector>

namespace dacoexec::test {
template<class Decoder>
void check_raw_block_limit(std::span<std::byte const> wire, field length_field, std::span<std::byte const> plain)
{
  REQUIRE_FALSE(plain.empty());
  Decoder decoder;
  for (auto limit : { std::size_t{ 0 }, plain.size() - 1, plain.size() }) {
    CAPTURE(limit);
    typename Decoder::limits_type const limits{ .max_output_bytes_ = plain.size() + 1, .max_block_size_ = limit };
    REQUIRE(Decoder::workspace_size(limits) == limit);
    std::vector<std::byte> scratch(limit);
    std::vector<std::byte> output(plain.size());
    REQUIRE(decoder.reset(limits, scratch).has_value());
    auto const step = decoder.step(wire, true, output, 32);
    if (limit == plain.size()) {
      REQUIRE(step.value_if());
      CHECK(*step.value_if() == step_status::done);
      CHECK(decoder.progress().delivered_bytes_ == plain.size());
      CHECK(std::ranges::equal(output, plain));
    } else {
      REQUIRE(step.error_if());
      CHECK(*step.error_if() == failure{ errc::output_limit_exceeded, length_field, 0 });
      CHECK(decoder.progress().written_ == 0);
      CHECK(decoder.progress().delivered_bytes_ == 0);
      CHECK(decoder.progress().blocks_ == 0);
    }
  }
}

// Include split fields, all short cuts and changes to individual wire bits.
// A mutation may itself encode a valid block.
template<class Decoder>
void check_lz_splits(std::vector<std::byte> wire,
  typename Decoder::limits_type limits,
  auto accepts,
  bool verified = false)
{
  for (std::size_t split = 0; split <= wire.size(); ++split) {
    REQUIRE(compare_lz<Decoder>(wire, limits, split, accepts, verified));
    REQUIRE(compare_lz<Decoder>(std::span(wire).first(split), limits, split / 2, accepts, verified));
    for (auto &value : wire) {
      for (unsigned mask = 1; mask < 256; mask <<= 1) {
        value ^= static_cast<std::byte>(mask);
        REQUIRE(compare_lz<Decoder>(wire, limits, split, accepts, verified));
        value ^= static_cast<std::byte>(mask);
      }
    }
  }
  Decoder decoder;
  auto const scratch = replay_storage(Decoder::workspace_size(limits));
  std::vector<std::byte> output(static_cast<std::size_t>(limits.max_output_bytes_));
  for (work_quota quota = 1; quota < 16 * (wire.size() + output.size() + 1); ++quota) {
    REQUIRE(decoder.reset(limits, scratch).has_value());
    auto const step = decoder.step(wire, true, output, quota);
    REQUIRE(step.value_if());
    if (*step.value_if() == step_status::done) { return; }
    REQUIRE(*step.value_if() == step_status::yielded);
    REQUIRE(decoder.cancel().has_value());
    REQUIRE_FALSE(decoder.step({}, false, {}, 1).has_value());
  }
  FAIL("A complete short stream must make bounded progress");
}
}// namespace dacoexec::test
#endif
