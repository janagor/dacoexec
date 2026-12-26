//! \file
//! Byte frequency counting with checked counters.

#ifndef DACOEXEC_MODEL_FREQUENCY_HPP
#define DACOEXEC_MODEL_FREQUENCY_HPP

#include <dacoexec/detail/concepts.hpp>
#include <dacoexec/detail/model/alphabet.hpp>
#include <dacoexec/detail/support/byte.hpp>
#include <dacoexec/result.hpp>

#include <array>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <ranges>
#include <utility>

namespace dacoexec::detail::model {

/**
 * Add one count for each byte in `input`.
 *
 * The range is read once and is not copied or buffered. Move-only, unsized,
 * and single-pass ranges are accepted. Each element is converted with the
 * same unsigned-byte rules as the rest of the library, including a proxy
 * whose value_type is a supported byte type. Signed character values keep
 * the low eight bits, so 0x00, 0x80, and 0xFF stay distinct.
 *
 * A counter stops at the maximum std::uint64_t. The next occurrence of that
 * symbol returns errc::numeric_overflow. Source exceptions propagate.
 * Either failure leaves earlier increments applied.
 *
 * @param frequencies Existing counters to mutate without clearing them.
 * @param input Byte input range consumed once.
 * @return Success or the first counter overflow.
 */
template<byte_input_range R>
constexpr auto accumulate_frequencies(frequency_table &frequencies, R &&input) -> result<void>
{
  auto &&range = std::forward<R>(input);
  auto cursor = std::ranges::begin(range);
  auto const last = std::ranges::end(range);
  while (cursor != last) {
    using source_value = std::ranges::range_value_t<R>;
    std::byte const value = dacoexec::detail::support::to_byte(static_cast<source_value>(*cursor));
    std::size_t const symbol = std::to_integer<unsigned char>(value);
    auto &count = frequencies.at(symbol);
    if (count == std::numeric_limits<std::uint64_t>::max()) {
      return result<void>::fail({ errc::numeric_overflow, field::normalized_counts });
    }
    ++count;
    std::ranges::advance(cursor, 1);
  }
  return result<void>::success();
}
}// namespace dacoexec::detail::model

#endif
