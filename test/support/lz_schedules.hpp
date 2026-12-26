//! Shared LZ schedule and diagnostic checks in ordinary and exception-disabled consumers.
#ifndef DACOEXEC_TEST_LZ_SCHEDULES_HPP
#define DACOEXEC_TEST_LZ_SCHEDULES_HPP
#include "archive_schedules.hpp"
#include <cstddef>
#include <cstdint>
#include <dacoexec/errc.hpp>
#include <dacoexec/lzf_decoder.hpp>
#include <span>

namespace dacoexec::test {
inline auto lzf_error(errc code) noexcept -> bool
{ return code == errc::invalid_payload || code == errc::truncated_input; }

template<class Decoder>
auto compare_lz(std::span<std::byte const> wire,
  typename Decoder::limits_type limits,
  std::size_t split,
  auto accepts,
  bool verified = false) -> bool
{
  constexpr std::uint32_t basis = 2166136261U;
  constexpr std::uint32_t prime = 16777619U;
  auto seed = basis;
  for (auto value : wire) { seed = (seed ^ std::to_integer<std::uint32_t>(value)) * prime; }
  if (split > wire.size()) { split = seed % (wire.size() + 1); }
  return compare_schedules<Decoder>(wire,
    seed,
    split,
    static_cast<std::size_t>(limits.max_output_bytes_),
    limits,
    replay_storage(Decoder::workspace_size(limits)),
    accepts,
    verified);
}

inline auto check_lzf(std::span<std::byte const> wire) -> bool
{
  constexpr unsigned bits = 8;
  if (wire.size() < 2) { return true; }
  auto const expected =
    std::to_integer<std::size_t>(wire.front()) + (std::to_integer<std::size_t>(wire.subspan(1).front()) << bits);
  return compare_lz<lzf::decoder>(wire.subspan(2),
    { .expected_size_ = expected, .max_input_bytes_ = schedule_limit, .max_output_bytes_ = expected },
    schedule_limit + 1,
    lzf_error);
}
}// namespace dacoexec::test
#endif
