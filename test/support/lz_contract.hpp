#ifndef DACOEXEC_TEST_LZ_CONTRACT_HPP
#define DACOEXEC_TEST_LZ_CONTRACT_HPP
#include "archive_schedules.hpp"
#include "lz_schedules.hpp"
#include <catch2/catch_test_macros.hpp>
#include <cstddef>
#include <dacoexec/decoder.hpp>
#include <span>
#include <vector>

namespace dacoexec::test {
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
