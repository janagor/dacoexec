//! Shared PPM and context range model result.
#ifndef DACOEXEC_DETAIL_ARITHMETIC_RANGE_INTERVAL_HPP
#define DACOEXEC_DETAIL_ARITHMETIC_RANGE_INTERVAL_HPP
#include <cstdint>
#include <dacoexec/result.hpp>
#include <optional>

namespace dacoexec::detail::arithmetic {
// A PPM escape advances the model without producing a byte.
using interval_result = result<std::optional<std::uint8_t>>;
}// namespace dacoexec::detail::arithmetic
#endif
