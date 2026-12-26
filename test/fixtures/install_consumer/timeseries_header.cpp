#include <cstddef>
#include <dacoexec/timeseries.hpp>
#include <span>
#include <vector>

[[nodiscard]] auto installed_timeseries_round_trip() -> bool
{
  namespace ts = dacoexec::timeseries;
  std::vector<ts::sample> const points{
    { .timestamp_ = 1, .value_bits_ = 0 }, { .timestamp_ = 2, .value_bits_ = 1 }, { .timestamp_ = 3, .value_bits_ = 0 }
  };
  std::vector<ts::sample> output(points.size());
  constexpr std::size_t max_sample_bytes = 19;
  std::vector<std::byte> bytes(max_sample_bytes * points.size());
  auto const size = ts::encode(points, bytes);
  return size.has_value() && ts::decode(std::span(bytes).first(*size.value_if()), points.size(), output).has_value()
         && output == points;
}
