#ifndef DACOEXEC_TEST_TIFF_SCHEDULES_HPP
#define DACOEXEC_TEST_TIFF_SCHEDULES_HPP
#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <dacoexec/archive.hpp>
#include <dacoexec/decoder.hpp>
#include <dacoexec/detail/support/crc32.hpp>
#include <dacoexec/encoder.hpp>
#include <dacoexec/result.hpp>
#include <dacoexec/tiff/decoder.hpp>
#include <optional>
#include <span>

namespace dacoexec::test {
struct tiff_observation
{
  std::uint64_t pages_{};
  std::uint64_t bytes_{};
  std::uint32_t hash_{};
  decode_progress progress_{};
  std::optional<failure> error_;
  auto operator==(tiff_observation const &) const noexcept -> bool = default;
};

// NOLINTBEGIN(cppcoreguidelines-avoid-magic-numbers,readability-magic-numbers) Quotas, capacities and schedule seed.
struct tiff_schedule
{
  std::size_t split_;
  work_quota quota_;
};

inline auto observe_tiff(std::span<std::byte const> file, tiff_schedule schedule) noexcept -> tiff_observation
{
  auto const split = schedule.split_;
  auto const quota = schedule.quota_;
  tiff_observation seen{};
  archive::memory_source const memory{ file };
  auto seed = static_cast<std::uint32_t>(file.size()) ^ 0x7d12e975U;
  auto const source = [&](std::uint64_t offset, std::span<std::byte> page) noexcept -> read_result {
    if (offset < split && split - offset < page.size()) { page = page.first(static_cast<unsigned>(split - offset)); }
    if (quota == 1) { page = page.first(1); }
    return memory(offset, page);
  };
  tiff::index index;
  tiff::decoder reader;
  constexpr std::size_t cap = 65536;
  constexpr tiff::limits limits{ .max_input_bytes_ = cap,
    .max_output_bytes_ = cap,
    .max_expanded_bytes_ = cap,
    .max_workspace_bytes_ = cap * 2,
    .max_pages_ = 4,
    .max_tags_ = 512,
    .max_blocks_ = 512 };
  std::array<std::byte, limits.max_workspace_bytes_> scratch{};
  scratch.fill(static_cast<std::byte>(quota));
  auto const reset = index.reset(file.size(), limits);
  if (auto const *bad = reset.error_if()) {
    seen.error_ = *bad;
    return seen;
  }
  for (;;) {
    auto const next = index.step(source, quota);
    if (auto const *bad = next.error_if()) {
      seen.error_ = *bad;
      return seen;
    }
    if (*next.value_if() == tiff::index_status::done) { return seen; }
    if (*next.value_if() != tiff::index_status::page) { continue; }
    ++seen.pages_;
    auto const selected = reader.reset(index.current(), limits, scratch);
    if (auto const *bad = selected.error_if()) {
      seen.error_ = *bad;
      return seen;
    }
    std::array<std::byte, 256> out{};
    for (;;) {
      seed = (seed * 1664525U) + 1013904223U;
      auto const page = quota == 1 ? seed % 17 : out.size();
      auto const step = reader.step(source, std::span(out).first(page), quota);
      auto progress = reader.progress();
      seen.bytes_ += progress.written_;
      seen.hash_ = detail::support::extend_crc32(seen.hash_, std::span(out).first(progress.written_));
      progress.consumed_ = progress.written_ = 0;
      seen.progress_ = progress;
      if (auto const *bad = step.error_if()) {
        seen.error_ = *bad;
        return seen;
      }
      if (*step.value_if() == step_status::done) { break; }
    }
  }
}

inline auto check_tiff_input(std::span<std::byte const> file) noexcept -> bool
{
  return observe_tiff(file, { .split_ = file.size() / 2, .quota_ = 1 })
         == observe_tiff(file, { .split_ = file.size(), .quota_ = 64 });
}

// NOLINTEND(cppcoreguidelines-avoid-magic-numbers,readability-magic-numbers)
}// namespace dacoexec::test
#endif
