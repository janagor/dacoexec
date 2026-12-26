#ifndef DACOEXEC_TEST_PNG_SCHEDULES_HPP
#define DACOEXEC_TEST_PNG_SCHEDULES_HPP
#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <dacoexec/png_decoder.hpp>
#include <optional>
#include <span>

namespace dacoexec::test {
struct png_observation
{
  std::uint64_t consumed_{};
  std::uint64_t delivered_{};
  std::uint64_t verified_{};
  std::uint32_t hash_{};
  std::optional<failure> error_;
  auto operator==(png_observation const &) const noexcept -> bool = default;
};

struct png_schedule
{
  work_quota quota_;
  std::size_t page_;
  std::size_t split_;
};

inline auto observe_png(std::span<std::byte const> wire, png_schedule const &schedule) noexcept -> png_observation
{
  auto const &[quota, page, split] = schedule;
  constexpr std::size_t capacity = 65536;
  constexpr std::size_t page_size = 256;
  constexpr std::byte dirty{ 0xAC };
  png_observation seen{};
  png::decoder decoder;
  std::array<std::byte, capacity> scratch{};
  scratch.fill(dirty);
  auto const started = decoder.reset({ .max_output_bytes_ = capacity }, scratch);
  if (!started.has_value()) {
    seen.error_ = *started.error_if();
    return seen;
  }
  bool final = split == wire.size();
  auto pending = wire.first(split);
  auto remaining = wire.subspan(split);
  std::array<std::byte, page_size> output{};
  for (;;) {
    auto const status = decoder.step(pending, final, std::span(output).first(page), quota);
    auto const progress = decoder.progress();
    pending = pending.subspan(progress.consumed_);
    seen.consumed_ = progress.input_bytes_;
    seen.delivered_ = progress.delivered_bytes_;
    seen.verified_ = progress.verified_bytes_;
    seen.hash_ = detail::support::extend_crc32(seen.hash_, std::span(output).first(progress.written_));
    if (auto const *error = status.error_if()) {
      seen.error_ = *error;
      return seen;
    }
    if (*status.value_if() == step_status::done) { return seen; }
    if (*status.value_if() == step_status::need_input) {
      if (!pending.empty() || final) {
        seen.error_ = failure{ errc::invalid_state, field::session };
        return seen;
      }
      pending = remaining;
      final = true;
    }
  }
}

inline auto check_png_input(std::span<std::byte const> bytes) noexcept -> bool
{
  constexpr std::size_t small_page = 7;
  constexpr std::size_t full_page = 256;
  constexpr work_quota bulk = 64;
  return observe_png(bytes, { .quota_ = 1, .page_ = small_page, .split_ = bytes.size() / 2 })
         == observe_png(bytes, { .quota_ = bulk, .page_ = full_page, .split_ = bytes.size() });
}
}// namespace dacoexec::test
#endif
