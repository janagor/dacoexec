#ifndef DACOEXEC_TEST_STRICT_HUFFMAN_CASES_HPP
#define DACOEXEC_TEST_STRICT_HUFFMAN_CASES_HPP
#include <algorithm>
#include <array>
#include <cstddef>
#include <dacoexec/decoder.hpp>
#include <dacoexec/errc.hpp>
#include <dacoexec/huffman/decoder.hpp>
#include <dacoexec/result.hpp>
#include <span>

namespace dacoexec::test {
// Two one-bit symbols, MSB sequence 0101, four zero padding bits,
// independent IEEE CRC32 of ABAB, and a complete END frame.
// NOLINTBEGIN(cppcoreguidelines-avoid-magic-numbers,readability-magic-numbers)
inline constexpr auto dhf_wire = []() -> auto {
  std::array<unsigned char, 291> wire{ 'D', 'H', 'F', '1', 0, 0, 0, 0, 1, 4, 0, 0, 0, 1, 0, 0, 0, 0x12, 0xe7, 0x42, 0 };
  wire.at(21 + 65) = 1;
  wire.at(21 + 66) = 1;
  wire.at(277) = 0x50;
  wire.at(278) = 255;
  return wire;
}();

inline auto huffman_checks() noexcept -> int
{
  static_assert(huffman::decoder_revision == 1);
  using decoder_type = huffman::decoder;
  decoder_type decoder;
  std::array<std::byte, 4> scratch{};
  std::array<std::byte, 4> output{};
  auto const input = std::as_bytes(std::span(dhf_wire));
  auto const reset = [&](std::size_t limit) noexcept -> bool {
    return decoder.reset({ .max_frame_size_ = scratch.size(), .max_output_bytes_ = limit }, scratch).has_value();
  };
  auto const small = decoder.reset({ .max_frame_size_ = 5 }, scratch);
  if (small.error_if() == nullptr || small.error_if()->code_ != errc::capacity_exceeded) { return 70; }
  if (!reset(3)) { return 71; }
  auto const rejected = decoder.step(input, true, output, 32);
  if (rejected.error_if() == nullptr
      || *rejected.error_if() != failure{ errc::output_limit_exceeded, field::plain_size, 72 }
      || decoder.progress().consumed_ != 21 || decoder.progress().decoded_bytes_ != 0
      || decoder.progress().written_ != 0) {
    return 72;
  }
  auto incomplete = dhf_wire;
  incomplete.at(21 + 65) = 2;
  if (!reset(4)) { return 83; }
  auto const malformed = decoder.step(std::as_bytes(std::span(incomplete)), true, output, 32);
  if (malformed.error_if() == nullptr
      || *malformed.error_if() != failure{ errc::invalid_frame, field::literal_tree, 168 }
      || decoder.progress().decoded_bytes_ != 0 || decoder.progress().written_ != 0) {
    return 84;
  }
  constexpr std::array expected{ std::byte{ 'A' }, std::byte{ 'B' }, std::byte{ 'A' }, std::byte{ 'B' } };
  for (auto index : { 17U, 277U }) {
    auto bad = dhf_wire;
    bad.at(index) ^= 1U;
    if (!reset(4)) { return 73; }
    auto const failure_status = decoder.step(std::as_bytes(std::span(bad)), true, output, 32);
    if (failure_status.error_if() == nullptr || decoder.progress().written_ != 0
        || decoder.progress().verified_bytes_ != 0 || decoder.progress().delivered_bytes_ != 0
        || decoder.progress().decoded_bytes_ != 4 || decoder.progress().bit_offset_ != 2224
        || decoder.progress().consumed_ != 278 || scratch != expected) {
      return 74;
    }
    if (index == 277 && *failure_status.error_if() != failure{ errc::invalid_payload, field::padding, 2220 }) {
      return 75;
    }
    if (index == 17 && *failure_status.error_if() != failure{ errc::checksum_mismatch, field::checksum, 136 }) {
      return 76;
    }
  }
  // Two singleton zero codes are complete before the invalid third bit.
  // The byte was fetched in full, but the last five bits are uninterpreted.
  auto singleton = dhf_wire;
  singleton.at(21 + 66) = 0;
  singleton.at(277) = 0x20;
  scratch.fill(std::byte{});
  if (!reset(4)) { return 85; }
  auto const branch = decoder.step(std::as_bytes(std::span(singleton)), true, output, 32);
  constexpr std::array prefix{ std::byte{ 'A' }, std::byte{ 'A' }, std::byte{}, std::byte{} };
  if (branch.error_if() == nullptr || *branch.error_if() != failure{ errc::invalid_payload, field::body, 2218 }
      || decoder.progress().bit_offset_ != 2219 || decoder.progress().input_bytes_ != 278
      || decoder.progress().consumed_ != 278 || decoder.progress().decoded_bytes_ != 2 || scratch != prefix
      || decoder.progress().verified_bytes_ != 0 || decoder.progress().delivered_bytes_ != 0
      || decoder.progress().written_ != 0) {
    return 86;
  }
  for (unsigned quota = 1; quota < 8; ++quota) {
    if (!reset(4)) { return 77; }
    auto const step = decoder.step(input, true, output, quota);
    if (step.value_if() == nullptr || *step.value_if() != step_status::yielded) { return 78; }
    auto const stop = decoder.cancel();
    if (stop.value_if() == nullptr || *stop.value_if() != step_status::cancelled || decoder.progress().complete_) {
      return 79;
    }
    auto const again = decoder.step({}, true, {}, 1);
    if (again.error_if() == nullptr || again.error_if()->code_ != errc::invalid_state) { return 80; }
  }
  if (!reset(4)) { return 81; }
  auto const step = decoder.step(input, true, output, 8);
  if (step.value_if() == nullptr || *step.value_if() != step_status::done || decoder.progress().verified_bytes_ != 4
      || decoder.progress().frames_ != 1 || decoder.progress().written_ != 4 || output != expected) {
    return 82;
  }
  return 0;
}

// NOLINTEND(cppcoreguidelines-avoid-magic-numbers,readability-magic-numbers)
}// namespace dacoexec::test
#endif
