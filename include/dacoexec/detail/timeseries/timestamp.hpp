//! \file
//! Checked interval changes in caller-defined ticks.
#ifndef DACOEXEC_DETAIL_TIMESERIES_TIMESTAMP_HPP
#define DACOEXEC_DETAIL_TIMESERIES_TIMESTAMP_HPP

#include <array>
#include <cstddef>
#include <cstdint>
#include <dacoexec/bit.hpp>
#include <dacoexec/detail/integer_coding/common.hpp>
#include <dacoexec/error.hpp>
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

  [[nodiscard]] auto width() const -> unsigned
  {
    for (auto bits : change_widths) {
      auto const sign = std::uint64_t{ 1 } << (bits - 1);
      if (magnitude_ < sign || (negative_ && magnitude_ == sign)) { return bits; }
    }
    throw exception(errc::numeric_overflow);
  }
};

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

inline auto read_change(bit_reader &reader) -> change
{
  if (!reader.read_bit()) { return {}; }
  unsigned width = word_bits;
  if (!reader.read_bit()) {
    width = short_width;
  } else if (!reader.read_bit()) {
    width = medium_width;
  } else if (!reader.read_bit()) {
    width = long_width;
  }
  auto const field = reader.read_bits(width);
  auto const sign = std::uint64_t{ 1 } << (width - 1);
  auto const negative = field >= sign;
  change const result{ .magnitude_ = negative ? sign - (field - sign) : field, .negative_ = negative };
  if (field == 0 || result.width() != width) { throw exception(errc::invalid_payload); }
  return result;
}

inline auto checked_add(std::uint64_t base, std::uint64_t increment) -> std::uint64_t
{
  if (increment > std::numeric_limits<std::uint64_t>::max() - base) { throw exception(errc::numeric_overflow); }
  return base + increment;
}

class timestamps
{
public:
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

  auto read(bit_reader &reader) -> std::uint64_t
  {
    if (index_++ < 2) {
      interval_ = reader.read_bits(word_bits);
    } else {
      auto const delta = read_change(reader);
      if (delta.negative_) {
        if (delta.magnitude_ > interval_) { throw exception(errc::numeric_overflow); }
        interval_ -= delta.magnitude_;
      } else {
        interval_ = checked_add(interval_, delta.magnitude_);
      }
    }
    previous_ = checked_add(previous_, interval_);
    return previous_;
  }

private:
  std::size_t index_ = 0;
  std::uint64_t previous_ = 0;
  std::uint64_t interval_ = 0;
};
}// namespace dacoexec::detail::timeseries
#endif
