#ifndef DACOEXEC_TEST_ZIP_SCHEDULES_HPP
#define DACOEXEC_TEST_ZIP_SCHEDULES_HPP
#include <array>
#include <cstddef>
#include <cstdint>
#include <dacoexec/zip_decoder.hpp>
#include <span>

namespace dacoexec::test {
// Drive both paths on untrusted archives. Compare failure positions and
// delivered prefixes even if a checksum or descriptor fails at the end.
struct zip_observation
{
  std::uint64_t entries_{};
  std::uint64_t bytes_{};
  std::uint32_t hash_{};
  std::optional<failure> error_{};
  auto operator==(zip_observation const &) const noexcept -> bool = default;
};

inline auto observe_zip(std::span<std::byte const> bytes, work_quota quota, std::size_t page) noexcept
  -> zip_observation
{
  zip_observation seen{};
  archive::memory_source const source{ bytes };
  zip::index index;
  zip::decoder reader;
  zip::limits const limits{ .max_output_bytes_ = 65536, .max_entries_ = 16 };
  auto const reset = index.reset(bytes.size(), limits);
  if (auto const *error = reset.error_if()) {
    seen.error_ = *error;
    return seen;
  }
  for (;;) {
    auto const next = index.step(source, quota);
    if (auto const *error = next.error_if()) {
      seen.error_ = *error;
      return seen;
    }
    if (*next.value_if() == zip::index_status::done) { return seen; }
    if (*next.value_if() != zip::index_status::entry) { continue; }
    ++seen.entries_;
    auto const selected = reader.reset(index.current(), limits);
    if (auto const *error = selected.error_if()) {
      seen.error_ = *error;
      return seen;
    }
    for (;;) {
      std::array<std::byte, 256> output{};
      auto const status = reader.step(source, std::span(output).first(page), quota);
      auto const count = reader.progress().written_;
      seen.bytes_ += count;
      seen.hash_ = detail::support::extend_crc32(seen.hash_, std::span(output).first(count));
      if (auto const *error = status.error_if()) {
        seen.error_ = *error;
        return seen;
      }
      if (*status.value_if() == step_status::done) { break; }
    }
  }
}

inline auto check_zip_input(std::span<std::byte const> bytes) noexcept -> bool
{ return observe_zip(bytes, 1, 7) == observe_zip(bytes, 64, 256); }
}// namespace dacoexec::test
#endif
