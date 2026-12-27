#ifndef DACOEXEC_TEST_TAR_SCHEDULES_HPP
#define DACOEXEC_TEST_TAR_SCHEDULES_HPP
#include <dacoexec/detail/support/crc32.hpp>
#include <dacoexec/tar/decoder.hpp>

namespace dacoexec::test {
struct tar_observation
{
  std::uint64_t consumed_{};
  std::uint64_t delivered_{};
  std::uint64_t verified_{};
  std::uint32_t hash_{};
  std::uint32_t names_{};
  std::optional<failure> error_;
  auto operator==(tar_observation const &) const noexcept -> bool = default;
};

struct tar_schedule
{
  std::size_t split_;
  work_quota quota_;
  std::size_t page_;
};

inline constexpr std::size_t tar_page_size = 256;

inline auto observe_tar(std::span<std::byte const> wire, tar_schedule schedule) noexcept -> tar_observation
{
  auto const [split, quota, page] = schedule;
  tar_observation seen{};
  tar::decoder parser;
  constexpr std::size_t capacity = 65536;
  static_cast<void>(parser.reset({ .max_output_bytes_ = capacity }, 0));
  bool final = split == wire.size();
  auto pending = wire.first(split);
  std::array<std::byte, tar_page_size> output{};
  for (;;) {
    auto const step = parser.step(pending, final, std::span(output).first(page), quota);
    auto const progress = parser.progress();
    pending = pending.subspan(progress.consumed_);
    seen.consumed_ = progress.input_bytes_;
    seen.delivered_ = progress.delivered_bytes_;
    seen.verified_ = progress.verified_bytes_;
    seen.hash_ = detail::support::extend_crc32(seen.hash_, std::span(output).first(progress.written_));
    if (auto const *error = step.error_if()) {
      seen.error_ = *error;
      return seen;
    }
    if (*step.value_if() == tar::status::done) { return seen; }
    if (*step.value_if() == tar::status::entry) {
      seen.names_ = detail::support::extend_crc32(seen.names_, parser.current().name_);
    }
    if (*step.value_if() == tar::status::need_input) {
      if (!pending.empty() || final) {
        seen.error_ = failure{ errc::invalid_state, field::session };
        return seen;
      }
      pending = wire.subspan(split);
      final = true;
    }
  }
}

inline auto check_tar_input(std::span<std::byte const> bytes) noexcept -> bool
{
  constexpr std::size_t small_page = 7;
  constexpr work_quota bulk = 64;
  return observe_tar(bytes, { .split_ = bytes.size() / 2, .quota_ = 1, .page_ = small_page })
         == observe_tar(bytes, { .split_ = bytes.size(), .quota_ = bulk, .page_ = tar_page_size });
}
}// namespace dacoexec::test
#endif
