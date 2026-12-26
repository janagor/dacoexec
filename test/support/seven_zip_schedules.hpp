#ifndef DACOEXEC_TEST_SEVEN_ZIP_SCHEDULES_HPP
#define DACOEXEC_TEST_SEVEN_ZIP_SCHEDULES_HPP
#include <array>
#include <cstddef>
#include <cstdint>
#include <dacoexec/archive.hpp>
#include <dacoexec/decoder.hpp>
#include <dacoexec/detail/support/crc32.hpp>
#include <dacoexec/encoder.hpp>
#include <dacoexec/result.hpp>
#include <dacoexec/seven_zip_decoder.hpp>
#include <optional>
#include <span>

namespace dacoexec::test {
// NOLINTBEGIN(cppcoreguidelines-avoid-magic-numbers,readability-magic-numbers) Quotas, capacities and schedule seed.
inline constexpr seven_zip::limits seven_zip_limits{ .max_input_bytes_ = 65536,
  .max_output_bytes_ = 65536,
  .max_folder_bytes_ = 65536,
  .max_total_bytes_ = 65536,
  .max_header_bytes_ = 16384,
  .max_expanded_header_bytes_ = 16384,
  .max_dictionary_bytes_ = 65536,
  .max_entries_ = 8,
  .max_folders_ = 8 };

struct seven_zip_observation
{
  std::uint64_t entries_{};
  std::uint64_t directories_{};
  std::uint64_t bytes_{};
  std::uint64_t verified_{};
  std::uint32_t names_{};
  std::uint32_t hash_{};
  decode_progress progress_{};
  std::optional<failure> error_;
  auto operator==(seven_zip_observation const &) const noexcept -> bool = default;
};

struct seven_zip_schedule
{
  std::size_t split_;
  work_quota quota_;
};

inline auto observe_seven_zip(std::span<std::byte const> file, seven_zip_schedule schedule) noexcept
  -> seven_zip_observation
{
  auto const split = schedule.split_;
  auto const quota = schedule.quota_;
  seven_zip_observation seen{};
  archive::memory_source const memory{ file };
  auto seed = static_cast<std::uint32_t>(file.size()) ^ 0x9dab4721U;
  auto const source = [&](std::uint64_t offset, std::span<std::byte> page) noexcept -> read_result {
    if (offset < split && split - offset < page.size()) { page = page.first(static_cast<unsigned>(split - offset)); }
    if (quota == 1) { page = page.first(1); }
    return memory(offset, page);
  };
  seven_zip::index index;
  seven_zip::decoder reader;
  std::array<std::byte, seven_zip::index::workspace_size(seven_zip_limits)> directory{};
  std::array<std::byte, seven_zip::decoder::workspace_size(seven_zip_limits)> scratch{};
  directory.fill(static_cast<std::byte>(quota));
  scratch.fill(static_cast<std::byte>(quota));
  auto const reset = index.reset(file.size(), seven_zip_limits, directory);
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
    if (*next.value_if() == seven_zip::index_status::done) { return seen; }
    if (*next.value_if() != seven_zip::index_status::entry) { continue; }
    ++seen.entries_;
    auto const &info = index.current().info();
    seen.names_ = detail::support::extend_crc32(seen.names_, info.name_);
    if (info.kind_ == archive::kind::directory) {
      ++seen.directories_;
      continue;
    }
    auto const started = reader.reset(index.current(), seven_zip_limits, scratch);
    if (auto const *bad = started.error_if()) {
      seen.error_ = *bad;
      return seen;
    }
    std::array<std::byte, 256> out{};
    for (;;) {
      seed = (seed * 1664525U) + 1013904223U;
      auto const count = quota == 1 ? seed % 17 : out.size();
      auto const step = reader.step(source, std::span(out).first(count), quota);
      auto progress = reader.progress();
      seen.bytes_ += progress.written_;
      seen.hash_ = detail::support::extend_crc32(seen.hash_, std::span(out).first(progress.written_));
      progress.consumed_ = progress.written_ = 0;
      seen.progress_ = progress;
      if (auto const *bad = step.error_if()) {
        seen.error_ = *bad;
        return seen;
      }
      if (*step.value_if() == step_status::done) {
        seen.verified_ += progress.verified_bytes_;
        break;
      }
    }
  }
}

inline auto check_seven_zip_input(std::span<std::byte const> file) noexcept -> bool
{
  return observe_seven_zip(file, { .split_ = file.size() / 2, .quota_ = 1 })
         == observe_seven_zip(file, { .split_ = file.size(), .quota_ = 64 });
}

// NOLINTEND(cppcoreguidelines-avoid-magic-numbers,readability-magic-numbers)
}// namespace dacoexec::test
#endif
