//! \file
//! Checked interval changes in caller-defined ticks.
#ifndef DACOEXEC_DETAIL_TIMESERIES_TIMESTAMP_HPP
#define DACOEXEC_DETAIL_TIMESERIES_TIMESTAMP_HPP

#include <array>
#include <cstddef>
#include <cstdint>
#include <dacoexec/detail/bit/input.hpp>
#include <dacoexec/detail/bit/output.hpp>
#include <dacoexec/detail/integer_coding/common.hpp>
#include <dacoexec/error.hpp>
#include <dacoexec/result.hpp>
#include <limits>

namespace dacoexec::detail::timeseries {
inline constexpr unsigned word_bits = std::numeric_limits<std::uint64_t>::digits;
inline constexpr unsigned short_width = 7;
inline constexpr unsigned medium_width = 9;
inline constexpr unsigned long_width = 12;
inline constexpr std::array<unsigned, 4> change_widths{ short_width, medium_width, long_width, word_bits };

struct change
{
  std::uint64_t magnitude_;
  bool negative_;

  [[nodiscard]] auto shortest() const noexcept -> unsigned
  {
    for (auto bits : change_widths) {
      auto const sign = std::uint64_t{ 1 } << (bits - 1);
      if (magnitude_ < sign || (negative_ && magnitude_ == sign)) { return bits; }
    }
    return 0;
  }

  [[nodiscard]] auto width() const -> unsigned
  {
    auto const size = shortest();
    if (size == 0) { throw exception(errc::numeric_overflow); }
    return size;
  }
};

inline auto write_change(bit::bounded_output &writer, change delta) noexcept -> result<void>
{
  if (delta.magnitude_ == 0) { return writer.write_bit(false); }
  auto const width = delta.shortest();
  if (width == 0) { return result<void>::fail({ errc::numeric_overflow, field::timestamp }); }
  for (auto bits : change_widths) {
    auto const status = writer.write_bit(true);
    if (!status.has_value()) { return status; }
    if (bits == width) { break; }
  }
  if (width != word_bits) {
    auto const end = writer.write_bit(false);
    if (!end.has_value()) { return end; }
  }
  return bit::write_low(writer, delta.negative_ ? 0 - delta.magnitude_ : delta.magnitude_, width);
}

inline auto write_change(integer_coding::bit_output auto &writer, change delta) -> void
{
  if (delta.magnitude_ == 0) {
    writer.write_bit(false);
    return;
  }
  auto const width = delta.width();
  for (auto bits : change_widths) {
    writer.write_bit(true);
    if (bits == width) { break; }
  }
  if (width != word_bits) { writer.write_bit(false); }
  // Take the low bits of the unsigned negation, including the INT64_MIN case.
  integer_coding::write_value(
    writer, { .value_ = delta.negative_ ? 0 - delta.magnitude_ : delta.magnitude_, .bit_count_ = width });
}

inline auto read_change(bit::input &reader) noexcept -> result<change>
{
  auto const start = reader.bit_offset();
  auto const present = reader.read_bit();
  if (!present.has_value()) { return result<change>::fail(*present.error_if()); }
  if (!*present.value_if()) { return result<change>::success({}); }
  for (auto width : change_widths) {
    if (width != word_bits) {
      auto const more = reader.read_bit();
      if (!more.has_value()) { return result<change>::fail(*more.error_if()); }
      if (*more.value_if()) { continue; }
    }
    auto const raw = reader.read_bits(width);
    if (!raw.has_value()) { return result<change>::fail(*raw.error_if()); }
    auto const bits = *raw.value_if();
    auto const sign = std::uint64_t{ 1 } << (width - 1);
    auto const negative = bits >= sign;
    change const delta{ .magnitude_ = negative ? sign - (bits - sign) : bits, .negative_ = negative };
    if (bits != 0 && delta.shortest() == width) { return result<change>::success(delta); }
    break;
  }
  return result<change>::fail({ errc::invalid_payload, field::timestamp, start });
}

class timestamps
{
public:
  auto write(bit::bounded_output &writer, std::uint64_t stamp) noexcept -> result<void>
  {
    if (stamp < previous_) { return result<void>::fail({ errc::invalid_argument, field::timestamp }); }
    auto const interval = stamp - previous_;
    auto const smaller = interval < interval_;
    auto const status =
      index_ < 2 ? bit::write_low(writer, interval, word_bits)
                 : write_change(writer,
                     { .magnitude_ = smaller ? interval_ - interval : interval - interval_, .negative_ = smaller });
    if (status.has_value()) {
      ++index_;
      previous_ = stamp;
      interval_ = interval;
    }
    return status;
  }

  auto write(integer_coding::bit_output auto &writer, std::uint64_t timestamp) -> void
  {
    if (timestamp < previous_) { throw exception(errc::invalid_argument); }
    auto const interval = timestamp - previous_;
    if (index_++ < 2) {
      integer_coding::write_value(writer, { .value_ = interval, .bit_count_ = word_bits });
    } else if (interval < interval_) {
      write_change(writer, { .magnitude_ = interval_ - interval, .negative_ = true });
    } else {
      write_change(writer, { .magnitude_ = interval - interval_, .negative_ = false });
    }
    previous_ = timestamp;
    interval_ = interval;
  }

  auto read(bit::input &reader) noexcept -> result<std::uint64_t>
  {
    using value = result<std::uint64_t>;
    auto const overflow = value::fail({ errc::numeric_overflow, field::timestamp, reader.bit_offset() });
    constexpr auto maximum = std::numeric_limits<std::uint64_t>::max();
    if (index_ < 2) {
      auto const raw = reader.read_bits(word_bits);
      if (!raw.has_value()) { return raw; }
      interval_ = *raw.value_if();
    } else {
      auto const delta = read_change(reader);
      if (!delta.has_value()) { return value::fail(*delta.error_if()); }
      auto const [magnitude, negative] = *delta.value_if();
      if (negative) {
        if (magnitude > interval_) { return overflow; }
        interval_ -= magnitude;
      } else {
        if (magnitude > maximum - interval_) { return overflow; }
        interval_ += magnitude;
      }
    }
    if (interval_ > maximum - previous_) { return overflow; }
    previous_ += interval_;
    ++index_;
    return value::success(previous_);
  }

private:
  std::size_t index_ = 0;
  std::uint64_t previous_ = 0;
  std::uint64_t interval_ = 0;
};
}// namespace dacoexec::detail::timeseries
#endif
