//! Shared public algorithm selector and internal validation.
#ifndef DACOEXEC_ANS_CODER_HPP
#define DACOEXEC_ANS_CODER_HPP
#include <cstdint>
#include <dacoexec/detail/ans/tans/transitions.hpp>

namespace dacoexec::ans {
enum class entropy_coder : std::uint8_t { rans, tans, rans4 };
}

namespace dacoexec::detail::ans {
using ::dacoexec::ans::entropy_coder;

}// namespace dacoexec::detail::ans
#endif
