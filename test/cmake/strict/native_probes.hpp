#ifndef DACOEXEC_TEST_STRICT_NATIVE_PROBES_HPP
#define DACOEXEC_TEST_STRICT_NATIVE_PROBES_HPP
#include "native_cases.hpp"
#include <array>
#include <dacoexec/adaptive_huffman_decoder.hpp>
#include <dacoexec/lz77_decoder.hpp>
#include <dacoexec/lz78_decoder.hpp>
#include <dacoexec/lzss_decoder.hpp>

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
  // Independent repeat.d77 from test/fixtures/lz77. The END fields are zero.
  static_assert(lz77::decoder_revision == 1);
  constexpr std::array<unsigned char, 39> lz77_repeat{ 0x44,
    0x37,
    0x37,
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
    0x05,
    0x00,
    0x00,
    0x00,
    0x7e,
    0xde,
    0x1c,
    0xaa,
    0x02,
    0x41,
    0x01,
    0x00,
    0x02,
    0xff };
  if (!check_native<lz77::decoder, 6>(lz77_repeat)) { return 91; }
  // Independent repeat.dss from test/fixtures/lzss. The END fields are zero.
  static_assert(lzss::decoder_revision == 1);
  constexpr std::array<unsigned char, 38> lzss_repeat{ 0x44,
    0x53,
    0x53,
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
    0x04,
    0x00,
    0x00,
    0x00,
    0x7e,
    0xde,
    0x1c,
    0xaa,
    0x01,
    0x41,
    0x00,
    0x20,
    0xff };
  if (!check_native<lzss::decoder, 6>(lzss_repeat)) { return 92; }
  // Independent repeat.d78 from test/fixtures/lz78. The END fields are zero.
  static_assert(lz78::decoder_revision == 1);
  constexpr std::array<unsigned char, 51> lz78_repeat{ 0x44,
    0x37,
    0x38,
    0x31,
    0x00,
    0x00,
    0x00,
    0x00,
    0x01,
    0x12,
    0x00,
    0x00,
    0x00,
    0x11,
    0x00,
    0x00,
    0x00,
    0x25,
    0xbb,
    0x9b,
    0xbf,
    0x00,
    0x00,
    0x41,
    0x01,
    0x00,
    0x41,
    0x02,
    0x00,
    0x41,
    0x03,
    0x00,
    0x41,
    0x04,
    0x00,
    0x41,
    0x03,
    0x00,
    0xff };
  if (!check_native<lz78::decoder, 18>(lz78_repeat)) { return 93; }
  return 0;
}

// NOLINTEND(cppcoreguidelines-avoid-magic-numbers,readability-magic-numbers)
}// namespace dacoexec::test
#endif
