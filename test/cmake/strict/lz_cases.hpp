#ifndef DACOEXEC_TEST_STRICT_LZ_CASES_HPP
#define DACOEXEC_TEST_STRICT_LZ_CASES_HPP
#include <algorithm>
#include <array>
#include <cstddef>
#include <dacoexec/decoder.hpp>
#include <dacoexec/lzf_decoder.hpp>
#include <dacoexec/result.hpp>
#include <span>

namespace dacoexec::test {
// NOLINTBEGIN(cppcoreguidelines-avoid-magic-numbers,readability-magic-numbers)
inline auto lzf_checks() -> int
{
  static_assert(lzf::decoder_revision == 1);
  constexpr std::array wire{ std::byte{ 0 }, std::byte{ 'A' }, std::byte{ 0xe0 }, std::byte{ 0xff }, std::byte{ 0 } };
  constexpr lzf::limits exact{ .expected_size_ = 265, .max_input_bytes_ = 5, .max_output_bytes_ = 265 };
  std::array<std::byte, lzf::decoder::workspace_size(exact)> scratch{}, output{};
  lzf::decoder decoder;
  if (decoder.reset(exact, std::span(scratch).first(264)).has_value() || decoder.step({}, false, {}, 1).has_value()) {
    return 115;
  }
  for (work_quota work = 1; work <= 8; ++work) {
    if (!decoder.reset(exact, scratch).has_value()) { return 115; }
    auto const step = decoder.step(wire, true, {}, work);
    if (!step.has_value() || !decoder.cancel().has_value() || decoder.progress().delivered_bytes_ != 0
        || decoder.step({}, true, {}, 1).has_value()) {
      return 115;
    }
  }
  if (!decoder.reset(exact, scratch).has_value()) { return 115; }
  auto changed = wire;
  changed.back() = std::byte{ 1 };
  auto const bad = decoder.step(changed, true, output, 32);
  if (!bad.error_if() || *bad.error_if() != failure{ errc::invalid_payload, field::match_distance, 16 }
      || decoder.progress().written_ != 0) {
    return 115;
  }
  if (!decoder.reset(exact, scratch).has_value()) { return 115; }
  auto const complete = decoder.step(wire, true, output, 32);
  if (!complete.has_value() || *complete.value_if() != step_status::done || decoder.progress().written_ != output.size()
      || decoder.progress().verified_bytes_ != 0
      || !std::ranges::all_of(output, [](std::byte value) -> bool { return value == std::byte{ 'A' }; })) {
    return 115;
  }
  return 0;
}

// NOLINTEND(cppcoreguidelines-avoid-magic-numbers,readability-magic-numbers)
}// namespace dacoexec::test
#endif
