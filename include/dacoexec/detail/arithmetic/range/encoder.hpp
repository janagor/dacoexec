//! \file
//! Carry-safe byte-oriented integer range encoder; see docs/range-coding.md.
#ifndef DACOEXEC_ARITHMETIC_RANGE_ENCODER_HPP
#define DACOEXEC_ARITHMETIC_RANGE_ENCODER_HPP

#include <dacoexec/detail/arithmetic/range/writer.hpp>
#include <dacoexec/error.hpp>
#include <vector>

namespace dacoexec::detail::arithmetic {
class range_encoder
{
public:
  void encode(std::uint32_t cumulative, std::uint32_t frequency, std::uint32_t total)
  {
    auto const status = writer_.encode(cumulative, frequency, total);
    if (auto const *error = status.error_if()) { throw exception(error->code_, "Invalid range encoding operation"); }
  }

  [[nodiscard]] auto finish() -> std::vector<std::byte>
  {
    std::vector<std::byte> output;
    auto const status = writer_.finish(output);
    if (auto const *error = status.error_if()) { throw exception(error->code_, "Range encoder already finished"); }
    return output;
  }

private:
  range_writer writer_;
};
}// namespace dacoexec::detail::arithmetic
#endif
