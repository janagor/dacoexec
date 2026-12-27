#ifndef DACOEXEC_TEST_LZMA_SCHEDULES_HPP
#define DACOEXEC_TEST_LZMA_SCHEDULES_HPP
#include "archive_schedules.hpp"
#include <dacoexec/lzma/decoder.hpp>

namespace dacoexec::test {
inline auto check_lzma_input(std::span<std::byte const> input) -> bool
{
  constexpr std::uint32_t basis = 2166136261U;
  constexpr std::uint32_t prime = 16777619U;
  auto seed = basis;
  for (auto value : input) { seed = (seed ^ std::to_integer<std::uint32_t>(value)) * prime; }
  auto const accepts = [](errc code) noexcept -> bool {
    return expected_archive_failure(code) || code == errc::truncated_input || code == errc::capacity_exceeded;
  };
  auto const check = [&](std::size_t split, std::size_t cap, bool raw) -> bool {
    constexpr unsigned dictionary = 4096;
    lzma::limits limits{ .max_output_bytes_ = cap, .max_dictionary_bytes_ = dictionary };
    if (raw) { limits.raw_ = lzma::raw_stream{ .properties_ = { .dictionary_size_ = dictionary } }; }
    return compare_schedules<lzma::decoder>(
      input, seed, split, cap, limits, replay_storage(lzma::decoder::workspace_size(limits)), accepts, false, false);
  };
  return check(seed % (input.size() + 1), schedule_limit, false)
         && check(input.size() / 2, seed % (schedule_limit + 1), true);
}
}// namespace dacoexec::test
#endif
