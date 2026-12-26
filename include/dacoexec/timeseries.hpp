//! \file
//! Project time-series blocks with caller-defined ticks and raw binary64 bits.
#ifndef DACOEXEC_TIMESERIES_HPP
#define DACOEXEC_TIMESERIES_HPP

#include <cstddef>
#include <cstdint>
#include <dacoexec/detail/bit/input.hpp>
#include <dacoexec/detail/bit/output.hpp>
#include <dacoexec/detail/timeseries/timestamp.hpp>
#include <dacoexec/detail/timeseries/value.hpp>
#include <dacoexec/result.hpp>
#include <limits>
#include <span>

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
[[nodiscard]] inline auto encode(std::span<sample const> input, std::span<std::byte> output) noexcept
  -> result<std::size_t>
{
  detail::bit::bounded_output writer(output);
  detail::timeseries::timestamps ticks;
  detail::timeseries::values values;
  for (auto const &point : input) {
    auto const stamp = ticks.write(writer, point.timestamp_);
    if (!stamp.has_value()) { return result<std::size_t>::fail(*stamp.error_if()); }
    auto const bits = values.write(writer, point.value_bits_);
    if (!bits.has_value()) { return result<std::size_t>::fail(*bits.error_if()); }
  }
  auto const end = writer.finish();
  if (!end.has_value()) { return result<std::size_t>::fail(*end.error_if()); }
  return result<std::size_t>::success(output.size() - writer.remaining_bytes());
}

//! Decode exactly count samples, accepting only zero padding to the next byte boundary.
[[nodiscard]] inline auto decode(std::span<std::byte const> input,
  std::size_t count,
  std::span<sample> output,
  decode_options options = {}) noexcept -> result<void>
{
  if (input.size() > options.max_input_bytes_) { return result<void>::fail({ errc::capacity_exceeded, field::input }); }
  if (count > options.max_samples_) { return result<void>::fail({ errc::output_limit_exceeded, field::output }); }
  constexpr auto byte_bits = std::numeric_limits<unsigned char>::digits;
  constexpr auto maximum = std::numeric_limits<std::size_t>::max();
  if (input.size() > maximum / byte_bits || count > maximum / sizeof(sample)) {
    return result<void>::fail({ errc::numeric_overflow, field::limits });
  }
  if (count > output.size()) { return result<void>::fail({ errc::capacity_exceeded, field::output }); }
  detail::bit::input reader;
  auto const ready = reader.reset(input, input.size() * byte_bits);
  if (!ready.has_value()) { return ready; }
  if (count > reader.remaining_bits() / 2) {
    return result<void>::fail({ errc::truncated_input, field::input, reader.remaining_bits() });
  }
  detail::timeseries::timestamps ticks;
  detail::timeseries::values values;
  for (auto &point : output.first(count)) {
    auto const stamp = ticks.read(reader);
    if (!stamp.has_value()) { return result<void>::fail(*stamp.error_if()); }
    auto const bits = values.read(reader);
    if (!bits.has_value()) { return result<void>::fail(*bits.error_if()); }
    point = { .timestamp_ = *stamp.value_if(), .value_bits_ = *bits.value_if() };
  }
  auto const start = reader.bit_offset();
  auto const padding = reader.remaining_bits();
  if (padding >= byte_bits) { return result<void>::fail({ errc::invalid_payload, field::end_of_stream, start }); }
  auto const last = reader.read_bits(static_cast<unsigned>(padding));
  if (!last.has_value()) { return result<void>::fail(*last.error_if()); }
  if (*last.value_if() != 0) { return result<void>::fail({ errc::invalid_payload, field::padding, start }); }
  return result<void>::success();
}
}// namespace dacoexec::timeseries
#endif
