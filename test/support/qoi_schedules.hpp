#ifndef DACOEXEC_TEST_QOI_SCHEDULES_HPP
#define DACOEXEC_TEST_QOI_SCHEDULES_HPP
#include "image_schedules.hpp"
#include <cstddef>
#include <cstdint>
#include <dacoexec/qoi_decoder.hpp>
#include <span>

namespace dacoexec::test {
using qoi_observation = image_observation;
using qoi_schedule = image_schedule;

inline auto observe_qoi(std::span<std::byte const> wire, qoi_schedule const &schedule) noexcept -> qoi_observation
{
  constexpr std::size_t capacity = 65536;
  qoi_observation seen{};
  qoi::decoder decoder;
  auto const started = decoder.reset({ .max_output_bytes_ = capacity });
  if (!started.has_value()) {
    seen.error_ = *started.error_if();
    return seen;
  }
  return observe_image(decoder, wire, schedule);
}

inline auto check_qoi_input(std::span<std::byte const> bytes) noexcept -> bool
{
  constexpr std::size_t small_page = 7;
  constexpr std::size_t full_page = 256;
  constexpr work_quota bulk = 64;
  return observe_qoi(bytes, { .quota_ = 1, .page_ = small_page, .split_ = bytes.size() / 2 })
         == observe_qoi(bytes, { .quota_ = bulk, .page_ = full_page, .split_ = bytes.size() });
}
}// namespace dacoexec::test
#endif
