#ifndef DACOEXEC_TEST_GIF_SCHEDULES_HPP
#define DACOEXEC_TEST_GIF_SCHEDULES_HPP
#include "image_schedules.hpp"
#include <dacoexec/gif_decoder.hpp>

namespace dacoexec::test {
inline auto observe_gif(std::span<std::byte const> wire, image_schedule const &schedule) noexcept -> image_observation
{
  constexpr std::size_t capacity = 65536;
  std::array<std::byte, capacity> canvas{};
  std::array<std::byte, capacity> previous{};
  gif::decoder decoder;
  static_cast<void>(decoder.reset({ .max_output_bytes_ = capacity }, canvas, previous));
  return observe_image(decoder, wire, schedule);
}

inline auto check_gif_input(std::span<std::byte const> bytes) noexcept -> bool
{
  constexpr std::size_t small_page = 7;
  constexpr std::size_t full_page = 256;
  constexpr work_quota bulk = 64;
  return observe_gif(bytes, { .quota_ = 1, .page_ = small_page, .split_ = bytes.size() / 2 })
         == observe_gif(bytes, { .quota_ = bulk, .page_ = full_page, .split_ = bytes.size() });
}
}// namespace dacoexec::test
#endif
