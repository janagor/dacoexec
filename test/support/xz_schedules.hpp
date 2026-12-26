#ifndef DACOEXEC_TEST_XZ_SCHEDULES_HPP
#define DACOEXEC_TEST_XZ_SCHEDULES_HPP
#include "archive_schedules.hpp"
#include <dacoexec/xz_decoder.hpp>

namespace dacoexec::test {
inline auto check_xz_input(std::span<std::byte const> input) -> bool
{
  constexpr std::uint32_t basis = 2166136261U;
  constexpr std::uint32_t prime = 16777619U;
  auto seed = basis;
  for (auto value : input) { seed = (seed ^ std::to_integer<std::uint32_t>(value)) * prime; }
  auto const accepts = [](errc code) noexcept -> bool {
    return expected_archive_failure(code) || code == errc::truncated_input || code == errc::capacity_exceeded
           || code == errc::unsupported_coder;
  };
  auto const check = [&](std::size_t split, std::size_t cap) -> bool {
    constexpr unsigned dictionary = 4096;
    constexpr unsigned records = 64;
    xz::limits const limits{ .max_output_bytes_ = cap, .max_records_ = records, .max_dictionary_bytes_ = dictionary };
    return compare_schedules<xz::decoder>(
      input, seed, split, cap, limits, replay_storage(xz::decoder::workspace_size(limits)), accepts, false, false);
  };
  return check(seed % (input.size() + 1), schedule_limit) && check(input.size() / 2, seed % (schedule_limit + 1));
}
}// namespace dacoexec::test
#endif
