#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <dacoexec/timeseries.hpp>
#include <span>
#include <vector>

// NOLINTNEXTLINE(readability-identifier-naming) Entry point required by libFuzzer.
extern "C" auto LLVMFuzzerTestOneInput(std::uint8_t const *data, std::size_t size) -> int
{
  namespace ts = dacoexec::timeseries;
  constexpr std::size_t limit = 4096;
  constexpr std::size_t max_count = limit / sizeof(ts::sample);
  constexpr unsigned byte_bits = 8;
  // At most 256 unsigned intervals of 56 bits each, so their sum cannot wrap.
  constexpr unsigned interval_bits = 56;
  if (size > limit) { return 0; }
  std::span input(data, size);
  auto const next = [&]() -> std::uint64_t {
    std::uint64_t result = 0;
    for (unsigned i = 0; i < sizeof(result) && !input.empty(); ++i) {
      result = (result << byte_bits) | input.front();
      input = input.subspan(1);
    }
    return result;
  };
  std::vector<ts::sample> points;
  points.reserve(max_count);
  std::uint64_t tick = 0;
  while (!input.empty() && points.size() < max_count) {
    tick += next() & ((std::uint64_t{ 1 } << interval_bits) - 1);
    points.push_back({ .timestamp_ = tick, .value_bits_ = next() });
  }
  constexpr ts::decode_options options{ .max_input_bytes_ = 2 * limit, .max_samples_ = max_count };
  std::vector<ts::sample> output(points.size());
  constexpr std::size_t max_sample_bytes = 19;
  std::vector<std::byte> wire(max_sample_bytes * points.size());
  auto const size_out = ts::encode(points, wire);
  if (!size_out.has_value()
      || !ts::decode(std::span(wire).first(*size_out.value_if()), points.size(), output, options).has_value()
      || output != points) {
    std::abort();
  }
  return 0;
}
