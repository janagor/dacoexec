//! \file
//! Bit-exact binary64 value coding with a reusable significant XOR window.
#ifndef DACOEXEC_DETAIL_TIMESERIES_VALUE_HPP
#define DACOEXEC_DETAIL_TIMESERIES_VALUE_HPP

#include <bit>
#include <cstdint>
#include <dacoexec/bit.hpp>
#include <dacoexec/detail/bit/input.hpp>
#include <dacoexec/detail/integer_coding/common.hpp>
#include <dacoexec/detail/timeseries/timestamp.hpp>
#include <dacoexec/error.hpp>
#include <dacoexec/result.hpp>

namespace dacoexec::detail::timeseries {
inline constexpr unsigned metadata_bits = 6;

struct window
{
  unsigned leading_ = 0;
  unsigned trailing_ = 0;

  auto operator==(window const &) const -> bool = default;

  [[nodiscard]] auto width() const -> unsigned { return word_bits - leading_ - trailing_; }

  [[nodiscard]] auto contains(window other) const -> bool
  { return leading_ <= other.leading_ && trailing_ <= other.trailing_; }
};

inline auto significant(std::uint64_t bits) -> window
{
  return { .leading_ = static_cast<unsigned>(std::countl_zero(bits)),
    .trailing_ = static_cast<unsigned>(std::countr_zero(bits)) };
}

inline auto read_window(bit::input &reader) noexcept -> result<window>
{
  auto const start = reader.bit_offset();
  auto const first = reader.read_bits(metadata_bits);
  if (!first.has_value()) { return result<window>::fail(*first.error_if()); }
  auto const second = reader.read_bits(metadata_bits);
  if (!second.has_value()) { return result<window>::fail(*second.error_if()); }
  auto const leading = static_cast<unsigned>(*first.value_if());
  auto const width = static_cast<unsigned>(*second.value_if()) + 1U;
  if (leading + width > word_bits) {
    return result<window>::fail({ errc::invalid_payload, field::value_window, start });
  }
  return result<window>::success({ .leading_ = leading, .trailing_ = word_bits - leading - width });
}

inline auto read_window(bit_reader &reader) -> window
{
  auto const leading = static_cast<unsigned>(reader.read_bits(metadata_bits));
  auto const width = static_cast<unsigned>(reader.read_bits(metadata_bits)) + 1U;
  if (leading + width > word_bits) { throw exception(errc::invalid_payload); }
  return { .leading_ = leading, .trailing_ = word_bits - leading - width };
}

class values
{
public:
  auto write(integer_coding::bit_output auto &writer, std::uint64_t bits) -> void
  {
    auto const difference = previous_ ^ bits;
    previous_ = bits;
    if (first_) {
      first_ = false;
      integer_coding::write_value(writer, { .value_ = bits, .bit_count_ = word_bits });
      return;
    }
    writer.write_bit(difference != 0);
    if (difference == 0) { return; }
    auto const exact = significant(difference);
    auto const fresh = !active_.contains(exact);
    writer.write_bit(fresh);
    if (fresh) {
      active_ = exact;
      writer.write_bits({ .value_ = exact.leading_, .bit_count_ = metadata_bits });
      writer.write_bits({ .value_ = exact.width() - 1, .bit_count_ = metadata_bits });
    }
    integer_coding::write_value(writer, { .value_ = difference >> active_.trailing_, .bit_count_ = active_.width() });
  }

  auto read(bit::input &reader) noexcept -> result<std::uint64_t>
  {
    using value = result<std::uint64_t>;
    if (first_) {
      auto const raw = reader.read_bits(word_bits);
      if (raw.has_value()) {
        previous_ = *raw.value_if();
        first_ = false;
      }
      return raw;
    }
    auto const start = reader.bit_offset();
    auto const changed = reader.read_bit();
    if (!changed.has_value()) { return value::fail(*changed.error_if()); }
    if (!*changed.value_if()) { return value::success(previous_); }
    auto const mode = reader.read_bit();
    if (!mode.has_value()) { return value::fail(*mode.error_if()); }
    auto const fresh = *mode.value_if();
    auto next = active_;
    if (fresh) {
      auto const layout = read_window(reader);
      if (!layout.has_value()) { return value::fail(*layout.error_if()); }
      next = *layout.value_if();
    }
    auto const invalid = value::fail({ errc::invalid_payload, field::value_window, start });
    if (next.width() == 0 || (fresh && active_.contains(next))) { return invalid; }
    auto const data = reader.read_bits(next.width());
    if (!data.has_value()) { return data; }
    auto const difference = *data.value_if() << next.trailing_;
    if (difference == 0 || (fresh && significant(difference) != next)) { return invalid; }
    active_ = next;
    previous_ ^= difference;
    return value::success(previous_);
  }

  auto read(bit_reader &reader) -> std::uint64_t
  {
    if (first_) {
      first_ = false;
      previous_ = reader.read_bits(word_bits);
    } else if (reader.read_bit()) {
      bool const fresh = reader.read_bit();
      auto const next = fresh ? read_window(reader) : active_;
      if (next.width() == 0 || (fresh && active_.contains(next))) { throw exception(errc::invalid_payload); }
      auto const difference = reader.read_bits(next.width()) << next.trailing_;
      if (difference == 0 || (fresh && significant(difference) != next)) { throw exception(errc::invalid_payload); }
      active_ = next;
      previous_ ^= difference;
    }
    return previous_;
  }

private:
  std::uint64_t previous_ = 0;
  // Empty until the first nonzero XOR. No nonempty window can be contained here.
  window active_{ .leading_ = word_bits, .trailing_ = 0 };
  bool first_ = true;
};
}// namespace dacoexec::detail::timeseries
#endif
