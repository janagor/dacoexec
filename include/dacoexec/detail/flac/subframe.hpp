//! RFC 9639 section 9.2. Incremental prediction and partitioned residuals.
#ifndef DACOEXEC_DETAIL_FLAC_SUBFRAME_HPP
#define DACOEXEC_DETAIL_FLAC_SUBFRAME_HPP
#include <dacoexec/detail/flac/frame.hpp>
#include <dacoexec/detail/integer_coding/zigzag.hpp>

namespace dacoexec::detail::flac {
class subframe
{
  enum class stage : std::uint8_t {
    header,
    wasted,
    constant,
    repeat,
    verbatim,
    warmup,
    precision,
    shift,
    coefficients,
    residual,
    parameter,
    escape,
    raw,
    unary,
    remainder,
    done
  };
  stage next_ = stage::header;
  unsigned block_{};
  unsigned channel_{};
  unsigned width_{};
  unsigned wasted_{};
  unsigned type_{};
  unsigned order_{};
  unsigned index_{};
  std::int64_t constant_{};
  std::array<std::int64_t, lpc_order> coefficients_{};
  unsigned precision_{};
  unsigned shift_{};
  unsigned coefficient_{};
  unsigned partition_{};
  unsigned end_{};
  unsigned parameter_bits_{};
  unsigned parameter_{};
  std::uint64_t quotient_{};
  static constexpr unsigned lpc = 32;
  static constexpr unsigned fixed_start = 8;
  static constexpr unsigned fixed_end = 12;
  static constexpr unsigned residual_header = 6;
  static constexpr unsigned shift_width = 5;
  static constexpr unsigned reserved_precision = 15;
  static constexpr auto largest = std::numeric_limits<std::uint32_t>::max() - 1U;

  void start_samples(input &source) noexcept
  {
    if (type_ == 0) {
      next_ = stage::constant;
      return;
    }
    if (type_ == 1) {
      next_ = stage::verbatim;
      return;
    }
    if (type_ >= lpc) {
      order_ = type_ - lpc + 1;
    } else {
      order_ = type_ - fixed_start;
      std::ranges::copy(fixed.at(order_), coefficients_.begin());
    }
    if (order_ >= block_) {
      source.fail(field::block_count);
      return;
    }
    next_ = order_ == 0 ? stage::residual : stage::warmup;
  }

  void header(input &source) noexcept
  {
    auto const position = source.position();
    std::uint64_t value{};
    if (!source.read(octet, value)) { return; }
    constexpr unsigned reserved = 128;
    if (value >= reserved) {
      source.fail(field::reserved, position);
      return;
    }
    type_ = static_cast<unsigned>(value >> 1U);
    if ((type_ > 1 && type_ < fixed_start) || (type_ > fixed_end && type_ < lpc)) {
      source.fail(field::method, position + 1);
      return;
    }
    if ((value & 1U) == 0) {
      start_samples(source);
    } else {
      next_ = stage::wasted;
    }
  }

  void wasted(input &source) noexcept
  {
    std::uint64_t value{};
    if (!source.read(1, value)) { return; }
    ++wasted_;
    if (--width_ == 0) {
      // Each consumed unary bit counts once, including the terminating one.
      source.fail(field::code_length, source.position() - wasted_);
      return;
    }
    if (value != 0) { start_samples(source); }
  }

  void put(samples data, std::int64_t sample) noexcept
  {
    data.write(index_++, channel_, sample);
    if (index_ == block_) { next_ = stage::done; }
  }

  void unencoded(input &source, samples data) noexcept
  {
    std::uint64_t value{};
    if (!source.read(width_, value)) { return; }
    auto const sample = signed_value(value, width_);
    if (next_ == stage::constant) {
      constant_ = sample;
      next_ = stage::repeat;
    }
    put(data, sample);
    if (next_ == stage::warmup && index_ == order_) { next_ = type_ >= lpc ? stage::precision : stage::residual; }
  }

  void model(input &source) noexcept
  {
    std::uint64_t value{};
    auto const position = source.position();
    if (next_ == stage::precision) {
      if (!source.read(4, value)) { return; }
      if (value == reserved_precision) {
        source.fail(field::code_length, position);
        return;
      }
      precision_ = static_cast<unsigned>(value) + 1;
      next_ = stage::shift;
    } else if (next_ == stage::shift) {
      if (!source.read(shift_width, value)) { return; }
      if (signed_value(value, shift_width) < 0) {
        source.fail(field::flags, position);
        return;
      }
      shift_ = static_cast<unsigned>(value);
      next_ = stage::coefficients;
    } else if (source.read(precision_, value)) {
      coefficients_.at(coefficient_++) = signed_value(value, precision_);
      if (coefficient_ == order_) { next_ = stage::residual; }
    }
  }

  void residual(input &source) noexcept
  {
    auto const position = source.position();
    std::uint64_t value{};
    if (!source.read(residual_header, value)) { return; }
    auto const method = static_cast<unsigned>(value >> 4U);
    if (method > 1) {
      source.fail(field::method, position);
      return;
    }
    parameter_bits_ = 4 + method;
    auto const partitions = 1U << (value & reserved_precision);
    partition_ = block_ / partitions;
    if (block_ % partitions != 0 || partition_ <= order_) {
      source.fail(field::block_count, position + 2);
      return;
    }
    next_ = stage::parameter;
  }

  void parameter(input &source) noexcept
  {
    std::uint64_t value{};
    if (next_ == stage::escape) {
      if (!source.read(shift_width, value)) { return; }
      parameter_ = static_cast<unsigned>(value);
      next_ = stage::raw;
      return;
    }
    if (!source.read(parameter_bits_, value)) { return; }
    parameter_ = static_cast<unsigned>(value);
    end_ += partition_;
    next_ = parameter_ == (1U << parameter_bits_) - 1 ? stage::escape : stage::unary;
  }

  // Every prior sample has already passed fits(width_). At most 32
  // signed 15-bit coefficients times signed 33-bit samples keep even
  // the unshifted sum within 52 signed bits, leaving room for residuals.
  void reconstruct(input &source, samples data, std::int64_t residual) noexcept
  {
    std::int64_t sum{};
    for (unsigned i = 0; i < order_; ++i) { sum += coefficients_.at(i) * data.read(index_ - 1 - i, channel_); }
    // NOLINTNEXTLINE(hicpp-signed-bitwise) C++20 arithmetic shift rounds down as required by FLAC.
    auto const sample = (sum >> shift_) + residual;
    if (!fits(sample, width_)) {
      source.fail(field::integer);
      return;
    }
    put(data, sample);
    if (next_ == stage::done) { return; }
    if (index_ == end_) {
      next_ = stage::parameter;
    } else if (next_ == stage::remainder) {
      next_ = stage::unary;
    }
  }

  // FLAC unary has a zero prefix and a terminating one. A long word
  // can cross both a work boundary and an input page.
  void unary(input &source) noexcept
  {
    for (unsigned bit = 0; bit < octet; ++bit) {
      std::uint64_t value{};
      if (!source.read(1, value)) { return; }
      if (value != 0) {
        next_ = stage::remainder;
        return;
      }
      if (++quotient_ > (largest >> parameter_)) {
        source.fail(field::integer);
        return;
      }
    }
  }

  void decode(input &source, samples data) noexcept
  {
    std::uint64_t raw{};
    if (!source.read(parameter_, raw)) { return; }
    if (next_ == stage::raw) {
      reconstruct(source, data, parameter_ == 0 ? 0 : signed_value(raw, parameter_));
      return;
    }
    auto const folded = (quotient_ << parameter_) | raw;
    if (folded > largest) {
      source.fail(field::integer);
      return;
    }
    quotient_ = 0;
    reconstruct(source, data, integer_coding::zigzag_decode(folded));
  }

public:
  // NOLINTNEXTLINE(bugprone-easily-swappable-parameters) Channel index and original bit depth.
  void reset(frame_header frame, unsigned channel, unsigned depth) noexcept
  {
    *this = {};
    block_ = frame.block_;
    channel_ = channel;
    auto const side =
      channel == 0 ? frame.assignment_ == side_right : frame.assignment_ == side_left || frame.assignment_ == mid_side;
    width_ = depth + static_cast<unsigned>(side);
  }

  [[nodiscard]] auto wasted_bits() const noexcept -> unsigned { return wasted_; }

  auto advance(input &source, samples data) noexcept -> bool
  {
    switch (next_) {
    case stage::header:
      header(source);
      break;
    case stage::wasted:
      wasted(source);
      break;
    case stage::constant:
    case stage::verbatim:
    case stage::warmup:
      unencoded(source, data);
      break;
    case stage::repeat:
      put(data, constant_);
      break;
    case stage::precision:
    case stage::shift:
    case stage::coefficients:
      model(source);
      break;
    case stage::residual:
      residual(source);
      break;
    case stage::parameter:
    case stage::escape:
      parameter(source);
      break;
    case stage::unary:
      unary(source);
      break;
    case stage::raw:
    case stage::remainder:
      decode(source, data);
      break;
    case stage::done:
      break;
    }
    return next_ == stage::done;
  }
};
}// namespace dacoexec::detail::flac
#endif
