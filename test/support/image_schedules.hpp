#ifndef DACOEXEC_TEST_IMAGE_SCHEDULES_HPP
#define DACOEXEC_TEST_IMAGE_SCHEDULES_HPP
#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <dacoexec/decoder.hpp>
#include <dacoexec/detail/support/crc32.hpp>
#include <optional>
#include <span>
#include <type_traits>

namespace dacoexec::test {
struct image_observation
{
  std::uint64_t consumed_{};
  std::uint64_t delivered_{};
  std::uint64_t verified_{};
  std::uint32_t hash_{};
  std::optional<failure> error_;
  auto operator==(image_observation const &) const noexcept -> bool = default;
};

struct image_schedule
{
  work_quota quota_;
  std::size_t page_;
  std::size_t split_;
};

inline auto observe_image(auto &decoder, std::span<std::byte const> wire, image_schedule const &schedule) noexcept
  -> image_observation
{
  auto const &[quota, page, split] = schedule;
  constexpr std::size_t page_size = 256;
  image_observation seen{};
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
    using state = std::remove_cvref_t<decltype(*status.value_if())>;
    if (*status.value_if() == state::done) { return seen; }
    if (*status.value_if() == state::need_input) {
      if (!pending.empty() || final) {
        seen.error_ = failure{ errc::invalid_state, field::session };
        return seen;
      }
      pending = remaining;
      final = true;
    }
  }
}

}// namespace dacoexec::test
#endif
