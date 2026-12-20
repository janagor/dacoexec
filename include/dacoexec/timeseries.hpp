//! \file
//! Project time-series blocks with caller-defined ticks and raw binary64 bits.
#ifndef DACOEXEC_TIMESERIES_HPP
#define DACOEXEC_TIMESERIES_HPP

#include <cstddef>
#include <cstdint>
#include <dacoexec/bit.hpp>
#include <dacoexec/detail/timeseries/timestamp.hpp>
#include <dacoexec/detail/timeseries/value.hpp>
#include <dacoexec/error.hpp>
#include <iterator>
#include <limits>
#include <span>
#include <vector>

namespace dacoexec::timeseries {
struct sample
{
  std::uint64_t timestamp_;
  std::uint64_t value_bits_;

  auto operator==(sample const &) const -> bool = default;
};

inline constexpr std::size_t default_input_bytes = 32U << 20U;
inline constexpr std::size_t default_sample_count = 1U << 20U;

struct decode_options
{
  std::size_t max_input_bytes_ = default_input_bytes;
  std::size_t max_samples_ = default_sample_count;
};

//! Encode nondecreasing timestamps and exact value bits. Retain the sample count separately.
[[nodiscard]] inline auto encode(std::span<sample const> input) -> std::vector<std::byte>
{
  // At most a 68-bit timestamp and a 78-bit value per sample.
  constexpr std::size_t bytes_per_sample = 19;
  std::vector<std::byte> output;
  if (input.size() > output.max_size() / bytes_per_sample) { throw exception(errc::numeric_overflow); }
  output.reserve(input.size() * bytes_per_sample);
  bit_writer writer(std::back_inserter(output));
  detail::timeseries::timestamps ticks;
  detail::timeseries::values values;
  for (auto const &point : input) {
    ticks.write(writer, point.timestamp_);
    values.write(writer, point.value_bits_);
  }
  static_cast<void>(writer.finish());
  return output;
}

//! Decode exactly count samples, accepting only zero padding to the next byte boundary.
[[nodiscard]] inline auto decode(std::span<std::byte const> input, std::size_t count, decode_options options = {})
  -> std::vector<sample>
{
  if (input.size() > options.max_input_bytes_) { throw exception(errc::capacity_exceeded); }
  if (count > options.max_samples_) { throw exception(errc::output_limit_exceeded); }
  constexpr auto byte_bits = std::numeric_limits<unsigned char>::digits;
  std::vector<sample> output;
  if (input.size() > std::numeric_limits<std::size_t>::max() / byte_bits || count > output.max_size()) {
    throw exception(errc::numeric_overflow);
  }
  bit_reader reader(input, input.size() * byte_bits);
  // Even a regular interval and unchanged value require two control bits.
  if (count > reader.remaining_bits() / 2) { throw exception(errc::truncated_input); }
  output.reserve(count);
  detail::timeseries::timestamps ticks;
  detail::timeseries::values values;
  for (std::size_t i = 0; i < count; ++i) {
    output.push_back({ .timestamp_ = ticks.read(reader), .value_bits_ = values.read(reader) });
  }
  auto const padding = reader.remaining_bits();
  if (padding >= byte_bits || reader.read_bits(static_cast<unsigned>(padding)) != 0) {
    throw exception(errc::invalid_payload);
  }
  return output;
}
}// namespace dacoexec::timeseries
#endif
