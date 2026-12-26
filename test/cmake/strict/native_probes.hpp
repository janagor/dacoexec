#ifndef DACOEXEC_TEST_STRICT_NATIVE_PROBES_HPP
#define DACOEXEC_TEST_STRICT_NATIVE_PROBES_HPP
#include "native_cases.hpp"
#include <array>
#include <dacoexec/adaptive_huffman_decoder.hpp>
#include <dacoexec/bwt_rle_decoder.hpp>
#include <dacoexec/lz77_decoder.hpp>
#include <dacoexec/lz78_decoder.hpp>
#include <dacoexec/lzss_decoder.hpp>
#include <dacoexec/lzw_decoder.hpp>

namespace dacoexec::test {
// NOLINTBEGIN(cppcoreguidelines-avoid-magic-numbers,readability-magic-numbers)
inline auto native_checks() noexcept -> int
{
  // Independent repeat.dah from test/fixtures/adaptive_huffman. The END fields are zero.
  static_assert(adaptive_huffman::decoder_revision == 1);
  // clang-format off
  // clang-format off
  // clang-format off
  constexpr std::array<unsigned char, 36> adaptive_huffman_repeat{
    0x44, 0x41, 0x48, 0x31, 0x00, 0x00, 0x00, 0x00, 0x01, 0x06, 0x00, 0x00,
    0x00, 0x02, 0x00, 0x00, 0x00, 0x7e, 0xde, 0x1c, 0xaa, 0x41, 0xf8, 0xff
  };
  // clang-format on
  // clang-format on
  // clang-format on
  if (!check_native<adaptive_huffman::decoder, 6>(adaptive_huffman_repeat)) { return 90; }
  if (!check_bad_native<adaptive_huffman::decoder, 6>(
        adaptive_huffman_repeat, 22, 0xf9, { errc::invalid_payload, field::padding, 181 }, 6)) {
    return 95;
  }
  // Independent repeat.d77 from test/fixtures/lz77. The END fields are zero.
  static_assert(lz77::decoder_revision == 1);
  // clang-format off
  // clang-format off
  // clang-format off
  constexpr std::array<unsigned char, 39> lz77_repeat{
    0x44, 0x37, 0x37, 0x31, 0x00, 0x00, 0x00, 0x00, 0x01, 0x06, 0x00, 0x00,
    0x00, 0x05, 0x00, 0x00, 0x00, 0x7e, 0xde, 0x1c, 0xaa, 0x02, 0x41, 0x01,
    0x00, 0x02, 0xff
  };
  // clang-format on
  // clang-format on
  // clang-format on
  if (!check_native<lz77::decoder, 6>(lz77_repeat)) { return 91; }
  if (!check_bad_native<lz77::decoder, 6>(
        lz77_repeat, 23, 0x02, { errc::invalid_payload, field::match_distance, 184 }, 1)) {
    return 96;
  }
  // Independent repeat.dss from test/fixtures/lzss. The END fields are zero.
  static_assert(lzss::decoder_revision == 1);
  // clang-format off
  // clang-format off
  // clang-format off
  constexpr std::array<unsigned char, 38> lzss_repeat{
    0x44, 0x53, 0x53, 0x31, 0x00, 0x00, 0x00, 0x00, 0x01, 0x06, 0x00, 0x00,
    0x00, 0x04, 0x00, 0x00, 0x00, 0x7e, 0xde, 0x1c, 0xaa, 0x01, 0x41, 0x00,
    0x20, 0xff
  };
  // clang-format on
  // clang-format on
  // clang-format on
  if (!check_native<lzss::decoder, 6>(lzss_repeat)) { return 92; }
  if (!check_bad_native<lzss::decoder, 6>(
        lzss_repeat, 24, 0x30, { errc::invalid_payload, field::match_length, 196 }, 1)) {
    return 97;
  }
  // Independent repeat.d78 from test/fixtures/lz78. The END fields are zero.
  static_assert(lz78::decoder_revision == 1);
  // clang-format off
  // clang-format off
  // clang-format off
  constexpr std::array<unsigned char, 51> lz78_repeat{
    0x44, 0x37, 0x38, 0x31, 0x00, 0x00, 0x00, 0x00, 0x01, 0x12, 0x00, 0x00,
    0x00, 0x11, 0x00, 0x00, 0x00, 0x25, 0xbb, 0x9b, 0xbf, 0x00, 0x00, 0x41,
    0x01, 0x00, 0x41, 0x02, 0x00, 0x41, 0x03, 0x00, 0x41, 0x04, 0x00, 0x41,
    0x03, 0x00, 0xff
  };
  // clang-format on
  // clang-format on
  // clang-format on
  if (!check_native<lz78::decoder, 18>(lz78_repeat)) { return 93; }
  if (!check_bad_native<lz78::decoder, 18>(
        lz78_repeat, 36, 0x00, { errc::invalid_payload, field::dictionary, 288 }, 15)) {
    return 98;
  }
  // Independent repeat.dlw from test/fixtures/lzw. The END fields are zero.
  static_assert(lzw::decoder_revision == 1);
  // clang-format off
  // clang-format off
  // clang-format off
  constexpr std::array<unsigned char, 39> lzw_repeat{
    0x44, 0x4c, 0x57, 0x31, 0x00, 0x00, 0x00, 0x00, 0x01, 0x06, 0x00, 0x00,
    0x00, 0x05, 0x00, 0x00, 0x00, 0x7e, 0xde, 0x1c, 0xaa, 0x04, 0x11, 0x00,
    0x10, 0x10, 0xff
  };
  // clang-format on
  // clang-format on
  // clang-format on
  if (!check_native<lzw::decoder, 6>(lzw_repeat)) { return 94; }
  if (!check_bad_native<lzw::decoder, 6>(lzw_repeat, 25, 0x11, { errc::invalid_payload, field::padding, 204 }, 6)) {
    return 99;
  }
  if (!check_bad_native<lzw::decoder, 6>(lzw_repeat, 21, 0x11, { errc::invalid_payload, field::dictionary, 168 }, 0)) {
    return 99;
  }
  // Independent repeat.dbr from test/fixtures/bwt_rle. The END fields are zero.
  static_assert(bwt_rle::decoder_revision == 1);
  // clang-format off
  constexpr std::array<unsigned char, 42> bwt_rle_repeat{
    0x44, 0x42, 0x52, 0x31, 0x00, 0x00, 0x00, 0x00, 0x01, 0x09, 0x00, 0x00,
    0x00, 0x08, 0x00, 0x00, 0x00, 0x89, 0xc0, 0x75, 0x33, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x41, 0x85, 0x00, 0xff
  };
  // clang-format on
  if (!check_native<bwt_rle::decoder, 9>(bwt_rle_repeat)) { return 105; }
  if (!check_bad_native<bwt_rle::decoder, 9>(
        bwt_rle_repeat, 21, 9, { errc::invalid_payload, field::primary_row, 168 }, 0)) {
    return 110;
  }
  if (!check_bad_native<bwt_rle::decoder, 9>(
        bwt_rle_repeat, 25, 0xff, { errc::invalid_payload, field::packet, 200 }, 0)) {
    return 110;
  }
  return 0;
}

// NOLINTEND(cppcoreguidelines-avoid-magic-numbers,readability-magic-numbers)
}// namespace dacoexec::test
#endif
