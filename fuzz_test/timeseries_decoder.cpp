#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <dacoexec/error.hpp>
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
  try {
    auto const result = ts::decode(std::as_bytes(input.subspan(2)), count, options);
    if (result.size() != count || result.size() > options.max_samples_) { std::abort(); }
  } catch (dacoexec::exception const &error) {
    auto const code = error.code();
    if (code != errc::invalid_payload && code != errc::numeric_overflow && code != errc::truncated_input
        && code != errc::output_limit_exceeded) {
      throw;
    }
  }
  return 0;
}
