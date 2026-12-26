#ifndef DACOEXEC_TEST_STRICT_NATIVE_PROBES_HPP
#define DACOEXEC_TEST_STRICT_NATIVE_PROBES_HPP
#include "native_cases.hpp"
#include <array>
#include <dacoexec/adaptive_huffman_decoder.hpp>

namespace dacoexec::test {
// NOLINTBEGIN(cppcoreguidelines-avoid-magic-numbers,readability-magic-numbers)
inline auto native_checks() noexcept -> int
{
  // Independent repeat.dah from test/fixtures/adaptive_huffman. The END fields are zero.
  static_assert(adaptive_huffman::decoder_revision == 1);
  constexpr std::array<unsigned char, 36> adaptive_huffman_repeat{ 0x44,
    0x41,
    0x48,
    0x31,
    0x00,
    0x00,
    0x00,
    0x00,
    0x01,
    0x06,
    0x00,
    0x00,
    0x00,
    0x02,
    0x00,
    0x00,
    0x00,
    0x7e,
    0xde,
    0x1c,
    0xaa,
    0x41,
    0xf8,
    0xff };
  if (!check_native<adaptive_huffman::decoder, 6>(adaptive_huffman_repeat)) { return 90; }
  return 0;
}

// NOLINTEND(cppcoreguidelines-avoid-magic-numbers,readability-magic-numbers)
}// namespace dacoexec::test
#endif
