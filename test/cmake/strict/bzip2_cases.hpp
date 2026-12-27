#ifndef DACOEXEC_TEST_STRICT_BZIP2_CASES_HPP
#define DACOEXEC_TEST_STRICT_BZIP2_CASES_HPP
#include <array>
#include <cstddef>
#include <dacoexec/bzip2/decoder.hpp>
#include <dacoexec/decoder.hpp>
#include <dacoexec/result.hpp>
#include <span>

namespace dacoexec::test {
// NOLINTBEGIN(cppcoreguidelines-avoid-magic-numbers,readability-magic-numbers) bzip2 1.0.8 singleton trace.
inline auto bzip2_checks() -> int
{
  static_assert(bzip2::decoder_revision == 1);
  constexpr std::array<unsigned char, 37> single{ 0x42,
    0x5a,
    0x68,
    0x31,
    0x31,
    0x41,
    0x59,
    0x26,
    0x53,
    0x59,
    0x81,
    0xb0,
    0x2d,
    0x8b,
    0,
    0,
    0,
    4,
    0,
    0x20,
    0,
    0x20,
    0,
    0x21,
    0x18,
    0x46,
    0x82,
    0xee,
    0x48,
    0xa7,
    0x0a,
    0x12,
    0x10,
    0x36,
    5,
    0xb1,
    0x60 };
  constexpr bzip2::limits exact{ .max_output_bytes_ = 1, .max_level_ = 1 };
  static_assert(bzip2::decoder::workspace_size(exact) == 502001);
  static_assert(bzip2::decoder::workspace_size() == 4518001);
  static std::array<std::byte, 502001> scratch{};
  std::array<std::byte, 1> output{};
  bzip2::decoder decoder;
  auto const wire = std::as_bytes(std::span(single));
  for (auto level : { 0U, 10U }) {
    bzip2::limits const invalid{ .max_level_ = level };
    if (decoder.workspace_size(invalid) != 0) { return 120; }
    auto const reset = decoder.reset(invalid, {});
    if (reset.error_if() == nullptr || *reset.error_if() != failure{ errc::invalid_argument, field::limits }
        || decoder.step({}, false, {}, 1).has_value()) {
      return 120;
    }
  }
  auto const short_reset = decoder.reset(exact, std::span(scratch).first(scratch.size() - 1));
  if (short_reset.error_if() == nullptr
      || *short_reset.error_if() != failure{ errc::capacity_exceeded, field::workspace }) {
    return 120;
  }
  auto const reject = [&](std::size_t bit, failure expected, std::size_t verified = 0) -> bool {
    auto bad = single;
    bad.at(bit / 8) ^= static_cast<unsigned char>(0x80U >> (bit % 8));
    if (!decoder.reset(exact, scratch).has_value()) { return false; }
    auto const step = decoder.step(std::as_bytes(std::span(bad)), true, output, 128);
    return step.error_if() != nullptr && *step.error_if() == expected && decoder.progress().verified_bytes_ == verified
           && decoder.progress().delivered_bytes_ == verified;
  };
  if (!reject(30, { errc::capacity_exceeded, field::level, 24 })
      || !reject(80, { errc::checksum_mismatch, field::checksum, 80 })
      || !reject(112, { errc::unsupported_coder, field::randomized, 112 })
      || !reject(136, { errc::invalid_payload, field::primary_row, 113 })
      || !reject(259, { errc::checksum_mismatch, field::combined_checksum, 259 }, 1)
      || !reject(295, { errc::invalid_payload, field::padding, 291 }, 1)) {
    return 120;
  }
  if (!decoder.reset({ .max_output_bytes_ = 0, .max_level_ = 1 }, scratch).has_value()) { return 120; }
  auto const limited = decoder.step(wire, true, output, 128);
  if (limited.error_if() == nullptr || *limited.error_if() != failure{ errc::output_limit_exceeded, field::body, 208 }
      || decoder.progress().decoded_bytes_ != 0 || decoder.progress().delivered_bytes_ != 0) {
    return 120;
  }
  if (!decoder.reset(exact, scratch).has_value()) { return 120; }
  auto const ready = decoder.step(wire, true, {}, 128);
  if (ready.value_if() == nullptr || *ready.value_if() != step_status::need_output
      || decoder.progress().verified_bytes_ != 1 || decoder.progress().bit_offset_ != 211
      || decoder.progress().input_bytes_ != 27 || !decoder.cancel().has_value()
      || decoder.step({}, true, {}, 1).has_value()) {
    return 120;
  }
  if (!decoder.reset(exact, scratch).has_value()) { return 120; }
  auto const complete = decoder.step(wire, true, output, 128);
  if (complete.value_if() == nullptr || *complete.value_if() != step_status::done || output.front() != std::byte{ 'A' }
      || decoder.progress().delivered_bytes_ != 1 || decoder.progress().verified_bytes_ != 1
      || decoder.progress().blocks_ != 1 || decoder.progress().members_ != 1) {
    return 120;
  }
  return 0;
}

// NOLINTEND(cppcoreguidelines-avoid-magic-numbers,readability-magic-numbers)
}// namespace dacoexec::test
#endif
