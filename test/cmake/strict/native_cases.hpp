//! Strict one-frame vectors. Plaintext is a run of A or a repeated pattern.
#ifndef DACOEXEC_TEST_STRICT_NATIVE_CASES_HPP
#define DACOEXEC_TEST_STRICT_NATIVE_CASES_HPP
#include <algorithm>
#include <array>
#include <cstddef>
#include <dacoexec/decoder.hpp>
#include <dacoexec/errc.hpp>
#include <dacoexec/result.hpp>
#include <span>

namespace dacoexec::test {
// The selected body diagnostic and the already decoded prefix must
// survive a terminal error. No bytes have passed frame verification.
template<class Decoder, std::size_t count, std::size_t size>
auto check_bad_native(std::array<unsigned char, size> wire,
  std::size_t index,
  unsigned char value,
  failure expected,
  std::size_t decoded) noexcept -> bool
{
  wire.at(index) = value;
  std::array<std::byte, Decoder::workspace_size(count)> scratch{};
  std::array<std::byte, count> output{};
  Decoder decoder;
  if (!decoder.reset({ .max_frame_size_ = count, .max_output_bytes_ = count }, scratch).has_value()) { return false; }
  auto const rejected = decoder.step(std::as_bytes(std::span(wire)), true, output, size * 4U);
  auto const progress = decoder.progress();
  return rejected.error_if() && *rejected.error_if() == expected && progress.decoded_bytes_ == decoded
         && progress.verified_bytes_ == 0 && progress.delivered_bytes_ == 0;
}

template<class Decoder, std::size_t count, std::size_t size>
auto check_native(std::array<unsigned char, size> wire, std::span<unsigned char const> pattern = {}) noexcept -> bool
{
  constexpr std::size_t first_crc = 17;
  constexpr std::size_t first_body = 21;
  constexpr std::size_t plain_bit = 72;
  constexpr std::size_t checksum_bit = 136;
  constexpr auto frame_max = 16U << 20U;
  constexpr work_quota budget = size * 4U;
  std::array<std::byte, Decoder::workspace_size(count)> scratch{};
  std::array<std::byte, count> output{};
  auto const input = std::as_bytes(std::span(wire));
  Decoder decoder;
  for (auto limit : { 0U, frame_max + 1U }) {
    auto const invalid = decoder.reset({ limit, count }, scratch);
    if (invalid.error_if() == nullptr || invalid.error_if()->code_ != errc::invalid_argument) { return false; }
    auto const inactive = decoder.step({}, false, {}, 1);
    if (inactive.error_if() == nullptr || inactive.error_if()->code_ != errc::invalid_state) { return false; }
  }
  auto const short_buffer = decoder.reset({ count, count }, std::span(scratch).first(scratch.size() - 1));
  if (short_buffer.error_if() == nullptr || short_buffer.error_if()->code_ != errc::capacity_exceeded) { return false; }
  for (auto cap : { std::size_t{}, count - 1 }) {
    if (!decoder.reset({ count, cap }, scratch).has_value()) { return false; }
    auto const limited = decoder.step(input, true, output, budget);
    if (limited.error_if() == nullptr
        || *limited.error_if() != failure{ errc::output_limit_exceeded, field::plain_size, plain_bit }
        || decoder.progress().consumed_ != first_body || decoder.progress().decoded_bytes_ != 0
        || decoder.progress().delivered_bytes_ != 0) {
      return false;
    }
  }
  wire.at(first_crc) ^= 1U;
  if (!decoder.reset({ count, count }, scratch).has_value()) { return false; }
  auto const rejected = decoder.step(input, true, output, budget);
  if (rejected.error_if() == nullptr
      || *rejected.error_if() != failure{ errc::checksum_mismatch, field::checksum, checksum_bit }
      || decoder.progress().decoded_bytes_ != count || decoder.progress().verified_bytes_ != 0
      || decoder.progress().delivered_bytes_ != 0) {
    return false;
  }
  wire.at(first_crc) ^= 1U;
  for (work_quota quota = 1; quota <= budget; ++quota) {
    if (!decoder.reset({ count, count }, scratch).has_value()) { return false; }
    output.fill(std::byte{});
    auto const status = decoder.step(input, true, output, quota);
    if (status.value_if() == nullptr) { return false; }
    if (*status.value_if() == step_status::done) {
      for (std::size_t i = 0; i < count; ++i) {
        auto const byte =
          pattern.empty() ? std::byte{ 'A' } : static_cast<std::byte>(pattern.subspan(i % pattern.size()).front());
        if (output.at(i) != byte) { return false; }
      }
      auto const progress = decoder.progress();
      return progress.complete_ && progress.consumed_ == size && progress.written_ == count
             && progress.verified_bytes_ == count && progress.frames_ == 1;
    }
    if (*status.value_if() != step_status::yielded) { return false; }
    auto const stopped = decoder.cancel();
    if (stopped.value_if() == nullptr || *stopped.value_if() != step_status::cancelled) { return false; }
    auto const again = decoder.step({}, true, {}, 1);
    if (again.error_if() == nullptr || again.error_if()->code_ != errc::invalid_state) { return false; }
  }
  return false;
}
}// namespace dacoexec::test
#endif
