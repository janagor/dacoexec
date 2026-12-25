//! Shared runtime checks for installed, exception-disabled and allocation probes.
#ifndef DACOEXEC_TEST_STRICT_STREAM_CASES_HPP
#define DACOEXEC_TEST_STRICT_STREAM_CASES_HPP

#include <algorithm>
#include <array>
#include <cstddef>
#include <dacoexec/deflate_decoder.hpp>
#include <dacoexec/gzip_decoder.hpp>
#include <dacoexec/zlib_decoder.hpp>
#include <span>

namespace dacoexec::test {
template<class Decoder>
auto cancel_stream(Decoder &decoder, std::span<std::byte const> wire, std::span<std::byte> output) noexcept -> bool
{
  // Stop after each transition of a small known-good stream. The next
  // iteration must recover from cancellation with the same decoder.
  constexpr work_quota maximum = 512;
  for (work_quota work = 1; work <= maximum; ++work) {
    if (!decoder.reset({ output.size() }).has_value()) { return false; }
    auto const step = decoder.step(wire, true, output, work);
    if (!step.has_value()) { return false; }
    if (*step.value_if() == step_status::done) { return decoder.progress().written_ == output.size(); }
    if (*step.value_if() != step_status::yielded) { return false; }
    auto const stop = decoder.cancel();
    if (!stop.has_value() || *stop.value_if() != step_status::cancelled) { return false; }
    auto const inactive = decoder.step({}, false, {}, 1);
    if (inactive.has_value() || inactive.error_if()->code_ != errc::invalid_state) { return false; }
  }
  return false;
}

// Exit codes identify individual checks in the mutation manifest.
namespace stream_error_code {
  inline constexpr int raw_reset = 30;
  inline constexpr int empty_block = 31;
  inline constexpr int extra_order = 32;
  inline constexpr int missing_history = 33;
  inline constexpr int match_limit = 34;
  inline constexpr int raw_cancel = 35;
  inline constexpr int zlib_reset = 40;
  inline constexpr int adler = 41;
  inline constexpr int zlib_cancel = 42;
  inline constexpr int gzip_reset = 50;
  inline constexpr int member_limit = 51;
  inline constexpr int member_crc = 52;
  inline constexpr int member_history = 53;
  inline constexpr int gzip_cancel = 54;
}// namespace stream_error_code

// NOLINTBEGIN(cppcoreguidelines-avoid-magic-numbers,readability-magic-numbers) Exact RFC wire values and positions.
inline auto deflate_checks() noexcept -> int
{
  static_assert(deflate::decoder_revision == 1);
  deflate::decoder decoder;
  std::array<std::byte, 259> output{};
  constexpr std::array<unsigned char, 10> blocks{ 0, 0, 0, 255, 255, 1, 0, 0, 255, 255 };
  if (!decoder.reset().has_value()) { return stream_error_code::raw_reset; }
  auto const paused = decoder.step(std::as_bytes(std::span(blocks)), true, {}, 3);
  if (!paused.has_value() || *paused.value_if() != step_status::yielded || decoder.progress().consumed_ != 5
      || decoder.progress().blocks_ != 1) {
    return stream_error_code::empty_block;
  }
  constexpr work_quota enough = 512;
  constexpr std::array<unsigned char, 3> missing{ 3, 2, 0 };
  if (!decoder.reset().has_value()) { return stream_error_code::raw_reset; }
  auto const early = decoder.step(std::as_bytes(std::span(missing)), true, output, enough);
  if (early.has_value() || early.error_if()->code_ != errc::invalid_payload || decoder.progress().written_ != 0) {
    return stream_error_code::missing_history;
  }
  // Fixed literal A followed by length symbol 269 and low-bit-first extra 01.
  constexpr std::array<unsigned char, 4> extra{ 0x73, 0xc4, 6, 0 };
  if (!decoder.reset().has_value()) { return stream_error_code::raw_reset; }
  auto const expanded = decoder.step(std::as_bytes(std::span(extra)), true, output, enough);
  constexpr std::size_t count = 21;
  if (!expanded.has_value() || *expanded.value_if() != step_status::done || decoder.progress().written_ != count
      || !std::ranges::all_of(
        std::span(output).first(count), [](auto byte) -> bool { return byte == std::byte{ 'A' }; })) {
    return stream_error_code::extra_order;
  }
  constexpr std::array<unsigned char, 4> match{ 0x73, 0x1c, 5, 0 };
  auto const wire = std::as_bytes(std::span(match));
  if (!decoder.reset({ output.size() - 1 }).has_value()) { return stream_error_code::raw_reset; }
  auto const limited = decoder.step(wire, true, output, enough);
  if (limited.has_value() || limited.error_if()->code_ != errc::output_limit_exceeded
      || decoder.progress().decoded_bytes_ != 1 || decoder.progress().written_ != 1) {
    return stream_error_code::match_limit;
  }
  if (!cancel_stream(decoder, wire, output) || decoder.progress().verified_bytes_ != 0) {
    return stream_error_code::raw_cancel;
  }
  return 0;
}

inline auto zlib_checks() noexcept -> int
{
  static_assert(zlib::decoder_revision == 1, "Required zlib decoder revision 1");
  zlib::decoder decoder;
  // Wikipedia with the final bit of Adler-32 flipped.
  std::array<unsigned char, 17> data{
    0x78, 0x9c, 0x0b, 0xcf, 0xcc, 0xce, 0x2c, 0x48, 0x4d, 0xc9, 0x4c, 4, 0, 0x11, 0xe6, 3, 0x99
  };
  auto const wire = std::as_bytes(std::span(data));
  std::array<std::byte, 9> output{};
  if (!decoder.reset().has_value()) { return stream_error_code::zlib_reset; }
  constexpr work_quota enough = 256;
  auto const corrupt = decoder.step(wire, true, output, enough);
  if (corrupt.has_value() || corrupt.error_if()->code_ != errc::checksum_mismatch
      || decoder.progress().written_ != output.size() || decoder.progress().verified_bytes_ != 0) {
    return stream_error_code::adler;
  }
  data.back() ^= 1U;
  if (!cancel_stream(decoder, wire, output) || decoder.progress().verified_bytes_ != output.size()) {
    return stream_error_code::zlib_cancel;
  }
  return 0;
}

inline auto gzip_checks() noexcept -> int
{
  static_assert(gzip::decoder_revision == 1);
  gzip::decoder decoder;
  // Two independent, one-byte members with a fixed literal A.
  constexpr std::array<unsigned char, 21> member{
    0x1f, 0x8b, 8, 0, 0, 0, 0, 0, 0, 0xff, 0x73, 4, 0, 0x8b, 0x9e, 0xd9, 0xd3, 1, 0, 0, 0
  };
  std::array<unsigned char, 2 * member.size()> data{};
  auto second = std::span(data).last(member.size());
  std::ranges::copy(member, data.begin());
  std::ranges::copy(member, second.begin());
  auto const wire = std::as_bytes(std::span(data));
  std::array<std::byte, 4> output{};
  constexpr work_quota enough = 512;
  if (!decoder.reset({ 1 }).has_value()) { return stream_error_code::gzip_reset; }
  auto const limited = decoder.step(wire, true, output, enough);
  if (limited.has_value() || limited.error_if()->code_ != errc::output_limit_exceeded
      || decoder.progress().written_ != 1 || decoder.progress().verified_bytes_ != 1) {
    return stream_error_code::member_limit;
  }

  constexpr std::size_t trailer = 8;
  second.last(trailer).front() ^= 1U;
  if (!decoder.reset().has_value()) { return stream_error_code::gzip_reset; }
  auto const corrupt = decoder.step(wire, true, output, enough);
  if (corrupt.has_value() || corrupt.error_if()->code_ != errc::checksum_mismatch || decoder.progress().written_ != 2
      || decoder.progress().members_ != 1 || decoder.progress().verified_bytes_ != 1) {
    return stream_error_code::member_crc;
  }

  // Length three at distance one is invalid at the start of a new member.
  constexpr std::size_t header = 10;
  constexpr std::array<unsigned char, 3> match{ 3, 2, 0 };
  std::ranges::copy(match, second.subspan(header).begin());
  if (!decoder.reset().has_value()) { return stream_error_code::gzip_reset; }
  auto const early = decoder.step(wire, true, output, enough);
  if (early.has_value() || early.error_if()->field_ != field::match_distance || decoder.progress().written_ != 1
      || decoder.progress().verified_bytes_ != 1) {
    return stream_error_code::member_history;
  }

  std::ranges::copy(member, second.begin());
  if (!cancel_stream(decoder, wire, std::span(output).first(2)) || decoder.progress().members_ != 2
      || decoder.progress().verified_bytes_ != 2) {
    return stream_error_code::gzip_cancel;
  }
  return 0;
}

// NOLINTEND(cppcoreguidelines-avoid-magic-numbers,readability-magic-numbers)
}// namespace dacoexec::test
#endif
