//! Shared arithmetic variant selector and availability validation.
#ifndef DACOEXEC_ARITHMETIC_CODER_HPP
#define DACOEXEC_ARITHMETIC_CODER_HPP
#include <cstdint>

namespace dacoexec::arithmetic {
enum class entropy_coder : std::uint8_t { static_range = 0, adaptive_range = 1, binary = 2, context_binary = 3 };
}

namespace dacoexec::detail::arithmetic {
using ::dacoexec::arithmetic::entropy_coder;

}// namespace dacoexec::detail::arithmetic
#endif
