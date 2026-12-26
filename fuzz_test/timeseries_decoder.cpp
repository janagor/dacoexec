#include <array>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <dacoexec/errc.hpp>
#include <dacoexec/timeseries.hpp>
#include <span>

// NOLINTNEXTLINE(readability-identifier-naming) Entry point required by libFuzzer.
extern "C" auto LLVMFuzzerTestOneInput(std::uint8_t const *data, std::size_t size) -> int
{
  namespace ts = dacoexec::timeseries;
  using dacoexec::errc;
  constexpr std::size_t limit = 64U << 10U;
  constexpr unsigned byte_bits = 8;
  constexpr ts::decode_options options{ .max_input_bytes_ = limit, .max_samples_ = limit / sizeof(ts::sample) };
  if (size < 2 || size > limit) { return 0; }
  std::span const input(data, size);
  auto const count = input.front() + (std::size_t{ input.first(2).back() } << byte_bits);
  std::array<ts::sample, options.max_samples_> output{};
  auto const status = ts::decode(std::as_bytes(input.subspan(2)), count, output, options);
  if (status.has_value()) {
    if (count > options.max_samples_) { std::abort(); }
  } else {
    auto const code = status.error_if()->code_;
    if (code != errc::invalid_payload && code != errc::numeric_overflow && code != errc::truncated_input
        && code != errc::output_limit_exceeded) {
      std::abort();
    }
  }
  return 0;
}
