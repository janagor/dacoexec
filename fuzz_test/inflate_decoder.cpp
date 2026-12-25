#include <array>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <dacoexec/deflate_decoder.hpp>
#include <span>

// NOLINTNEXTLINE(readability-identifier-naming) Entry point required by libFuzzer.
extern "C" auto LLVMFuzzerTestOneInput(std::uint8_t const *data, std::size_t size) -> int
{
  constexpr std::size_t limit = 64U << 10U;
  if (size > limit) { return 0; }
  std::array<std::byte, limit> output{};
  dacoexec::deflate::decoder decoder;
  if (!decoder.reset({ .max_output_bytes_ = limit }).has_value()) { std::abort(); }
  auto const step = decoder.step(std::as_bytes(std::span(data, size)), true, output, 64 * limit);
  if (auto const *error = step.error_if()) {
    if (error->code_ != dacoexec::errc::invalid_payload && error->code_ != dacoexec::errc::truncated_input
        && error->code_ != dacoexec::errc::output_limit_exceeded) {
      std::abort();
    }
  } else if (*step.value_if() != dacoexec::step_status::done) {
    std::abort();
  }
  return 0;
}
