//! Split, truncation and corruption checks for small independent native archives.
#ifndef DACOEXEC_TEST_NATIVE_CONTRACT_HPP
#define DACOEXEC_TEST_NATIVE_CONTRACT_HPP
#include "../archive_contract.hpp"
#include "archive_cases.hpp"
#include "archive_schedules.hpp"
#include <catch2/catch_test_macros.hpp>
#include <cstddef>
#include <cstdint>
#include <dacoexec/errc.hpp>
#include <span>

namespace dacoexec::test {
template<class Decoder> void check_native_contract(archive::known_archives const &known)
{
  constexpr std::uint32_t seed = 0x7ca1fa49U;
  constexpr auto bits = 8U;
  auto const limits = typename Decoder::limits_type{ schedule_limit, schedule_limit };
  CHECK(valid_archive<Decoder>(known.empty_, { schedule_limit, 0 }).empty());
  CHECK(valid_archive<Decoder>(known.raw_, limits)
        == archive::bytes{ known.raw_.at(archive::archive_header + archive::frame_header) });
  CHECK(valid_archive<Decoder>(known.compressed_, limits) == known.plain_);
  for (auto const *source : { &known.empty_, &known.raw_, &known.compressed_ }) {
    auto wire = *source;
    for (std::size_t split = 0; split <= wire.size(); ++split) {
      CAPTURE(split, wire.size());
      REQUIRE(compare_archive_schedules<Decoder>(wire, seed, split, schedule_limit));
      if (split != wire.size()) {
        CHECK(archive_error<Decoder>(std::span(wire).first(split), limits) == errc::truncated_archive);
      }
    }
    for (std::size_t index = 0; index != wire.size(); ++index) {
      for (unsigned bit = 0; bit != bits; ++bit) {
        CAPTURE(index, bit);
        wire.at(index) ^= std::byte{ 1 } << bit;
        REQUIRE(check_archive_input<Decoder>(wire));
        wire.at(index) ^= std::byte{ 1 } << bit;
      }
    }
    wire.push_back(std::byte{});
    CHECK(archive_error<Decoder>(wire, limits) == errc::invalid_archive);
  }
  auto damaged = known.compressed_;
  damaged.at(archive::archive_header + archive::crc_offset) ^= std::byte{ 1 };
  for (std::size_t split = 0; split <= damaged.size(); ++split) {
    REQUIRE(compare_archive_schedules<Decoder>(damaged, seed, split, schedule_limit));
  }
}
}// namespace dacoexec::test
#endif
