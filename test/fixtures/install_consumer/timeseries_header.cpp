#include <dacoexec/timeseries.hpp>
#include <vector>

[[nodiscard]] auto installed_timeseries_round_trip() -> bool
{
  namespace ts = dacoexec::timeseries;
  std::vector<ts::sample> const points{
    { .timestamp_ = 1, .value_bits_ = 0 }, { .timestamp_ = 2, .value_bits_ = 1 }, { .timestamp_ = 3, .value_bits_ = 0 }
  };
  std::vector<ts::sample> output(points.size());
  return ts::decode(ts::encode(points), points.size(), output).has_value() && output == points;
}
