#ifndef DACOEXEC_TEST_STRICT_LZ_CASES_HPP
#define DACOEXEC_TEST_STRICT_LZ_CASES_HPP
#include <algorithm>
#include <array>
#include <cstddef>
#include <dacoexec/decoder.hpp>
#include <dacoexec/lz4/decoder.hpp>
#include <dacoexec/lzf/decoder.hpp>
#include <dacoexec/result.hpp>
#include <dacoexec/snappy/decoder.hpp>
#include <limits>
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
  constexpr auto largest = std::numeric_limits<std::size_t>::max();
  constexpr lzf::limits too_large{ .expected_size_ = lzf::default_block_size + 1 };
  constexpr lzf::limits too_wide{ .expected_size_ = largest, .max_output_bytes_ = largest };
  static_assert(lzf::decoder::workspace_size(too_large) == 0);
  static_assert(lzf::decoder::workspace_size(too_wide) == 0);
  auto const limited = decoder.reset(too_large, {});
  auto const overflow = decoder.reset(too_wide, {});
  if (!limited.error_if() || *limited.error_if() != failure{ errc::output_limit_exceeded, field::limits }
      || !overflow.error_if() || *overflow.error_if() != failure{ errc::numeric_overflow, field::limits }
      || decoder.step({}, true, {}, 1).has_value()) {
    return 115;
  }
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

inline auto lz4_checks() -> int
{
  static_assert(lz4::decoder_revision == 1 && lz4::block_decoder_revision == 1);
  constexpr std::array<unsigned char, 27> frame{ 0x04,
    0x22,
    0x4d,
    0x18,
    0x60,
    0x40,
    0x82,
    0x0c,
    0,
    0,
    0,
    0x1f,
    0x41,
    1,
    0,
    0xff,
    0x14,
    0x50,
    0x41,
    0x41,
    0x41,
    0x41,
    0x41,
    0,
    0,
    0,
    0 };
  auto const wire = std::as_bytes(std::span(frame));
  auto const raw = wire.subspan(11, 12);
  std::array<std::byte, 300> output{};
  constexpr lz4::limits exact{ .max_output_bytes_ = 300, .max_block_size_ = 65536 };
  std::array<std::byte, lz4::decoder::workspace_size(exact)> scratch{};
  lz4::block_decoder block;
  if (!block.reset({ .max_output_bytes_ = 300 }, scratch).has_value()) { return 116; }
  auto const decoded = block.step(raw, true, output, 32);
  if (!decoded.has_value() || *decoded.value_if() != step_status::done || block.progress().written_ != 300
      || block.progress().verified_bytes_ != 0
      || !std::ranges::all_of(output, [](std::byte value) -> bool { return value == std::byte{ 'A' }; })) {
    return 116;
  }
  auto broken = frame;
  broken.at(13) = 0;
  if (!block.reset({ .max_output_bytes_ = 300 }, scratch).has_value()) { return 116; }
  auto const bad = block.step(std::as_bytes(std::span(broken)).subspan(11, 12), true, output, 32);
  if (!bad.error_if() || *bad.error_if() != failure{ errc::invalid_payload, field::match_distance, 16 }
      || block.progress().written_ != 0) {
    return 116;
  }
  lz4::decoder stream;
  if (stream.reset(exact, std::span(scratch).first(scratch.size() - 1)).has_value()
      || stream.step({}, true, {}, 1).has_value()) {
    return 117;
  }
  if (!stream.reset(exact, scratch).has_value()) { return 117; }
  auto const damaged = stream.step(std::as_bytes(std::span(broken)), true, output, 64);
  if (!damaged.error_if() || *damaged.error_if() != failure{ errc::invalid_payload, field::match_distance, 104 }
      || stream.progress().written_ != 0) {
    return 117;
  }
  if (!stream.reset(exact, scratch).has_value()) { return 117; }
  auto const ready = stream.step(wire, true, {}, 64);
  if (!ready.has_value() || *ready.value_if() != step_status::need_output || stream.progress().blocks_ != 1
      || !stream.cancel().has_value()) {
    return 117;
  }
  if (!stream.reset(exact, scratch).has_value()) { return 117; }
  auto const done = stream.step(wire, true, output, 64);
  if (!done.has_value() || *done.value_if() != step_status::done || stream.progress().written_ != 300
      || stream.progress().verified_bytes_ != 0 || stream.progress().frames_ != 1) {
    return 117;
  }
  return 0;
}

inline auto snappy_checks() -> int
{
  static_assert(snappy::decoder_revision == 1 && snappy::block_decoder_revision == 1);
  constexpr std::array<unsigned char, 39> frame{ 0xff,
    6,
    0,
    0,
    0x73,
    0x4e,
    0x61,
    0x50,
    0x70,
    0x59,
    0,
    0x19,
    0,
    0,
    0xcc,
    0xcf,
    0x89,
    0xc7,
    0xac,
    2,
    8,
    0x61,
    0x62,
    0x63,
    0xfe,
    3,
    0,
    0xfe,
    3,
    0,
    0xfe,
    3,
    0,
    0xfe,
    3,
    0,
    0xa2,
    3,
    0 };
  auto const wire = std::as_bytes(std::span(frame));
  auto const raw = wire.subspan(18);
  std::array<std::byte, 300> output{}, scratch{};
  snappy::block_decoder block;
  if (!block.reset({ .max_output_bytes_ = 300 }, scratch).has_value()) { return 118; }
  auto const decoded = block.step(raw, true, output, 128);
  if (!decoded.has_value() || *decoded.value_if() != step_status::done || block.progress().written_ != 300
      || block.progress().verified_bytes_ != 0) {
    return 118;
  }
  for (std::size_t i = 0; i < output.size(); ++i) {
    if (output.at(i) != static_cast<std::byte>('a' + i % 3)) { return 118; }
  }
  if (!block.reset({ .max_output_bytes_ = 299 }, scratch).has_value()) { return 118; }
  auto const limited = block.step(raw, true, output, 128);
  if (!limited.error_if() || *limited.error_if() != failure{ errc::output_limit_exceeded, field::plain_size, 0 }
      || block.progress().decoded_bytes_ != 0) {
    return 118;
  }
  constexpr snappy::limits exact{ .max_output_bytes_ = 300 };
  snappy::decoder stream;
  if (stream.reset(exact, std::span(scratch).first(299)).has_value() || stream.step({}, true, {}, 1).has_value()) {
    return 119;
  }
  auto broken = frame;
  broken.at(14) ^= 1;
  if (!stream.reset(exact, scratch).has_value()) { return 119; }
  auto const damaged = stream.step(std::as_bytes(std::span(broken)), true, output, 128);
  if (!damaged.error_if() || *damaged.error_if() != failure{ errc::checksum_mismatch, field::checksum, 112 }
      || stream.progress().written_ != 0 || stream.progress().verified_bytes_ != 0) {
    return 119;
  }
  if (!stream.reset(exact, scratch).has_value()) { return 119; }
  auto const ready = stream.step(wire, true, {}, 128);
  if (!ready.has_value() || *ready.value_if() != step_status::need_output || stream.progress().verified_bytes_ != 300
      || !stream.cancel().has_value()) {
    return 119;
  }
  if (!stream.reset(exact, scratch).has_value()) { return 119; }
  auto const done = stream.step(wire, true, output, 128);
  if (!done.has_value() || *done.value_if() != step_status::done || stream.progress().written_ != 300
      || stream.progress().verified_bytes_ != 300 || stream.progress().blocks_ != 1) {
    return 119;
  }
  return 0;
}

// NOLINTEND(cppcoreguidelines-avoid-magic-numbers,readability-magic-numbers)
}// namespace dacoexec::test
#endif
