#ifndef DACOEXEC_TEST_PNG_SCHEDULES_HPP
#define DACOEXEC_TEST_PNG_SCHEDULES_HPP
#include "image_schedules.hpp"
#include <array>
#include <cstddef>
#include <cstdint>
#include <dacoexec/png/decoder.hpp>
#include <span>

namespace dacoexec::test {
using png_observation = image_observation;
using png_schedule = image_schedule;

inline auto observe_png(std::span<std::byte const> wire, png_schedule const &schedule) noexcept -> png_observation
{
  constexpr std::size_t capacity = 65536;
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
  return observe_image(decoder, wire, schedule);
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
