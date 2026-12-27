#ifndef DACOEXEC_TEST_STRICT_NATIVE_PROBES_HPP
#define DACOEXEC_TEST_STRICT_NATIVE_PROBES_HPP
#include "native_cases.hpp"
#include <array>
#include <dacoexec/adaptive_huffman/decoder.hpp>
#include <dacoexec/ans/decoder.hpp>
#include <dacoexec/arithmetic/decoder.hpp>
#include <dacoexec/bwt_rle/decoder.hpp>
#include <dacoexec/context_range/decoder.hpp>
#include <dacoexec/fse/decoder.hpp>
#include <dacoexec/lz77/decoder.hpp>
#include <dacoexec/lz78/decoder.hpp>
#include <dacoexec/lzss/decoder.hpp>
#include <dacoexec/lzw/decoder.hpp>
#include <dacoexec/ppm/decoder.hpp>
#include <dacoexec/ppm3/decoder.hpp>

namespace dacoexec::test {
// NOLINTBEGIN(cppcoreguidelines-avoid-magic-numbers,readability-magic-numbers)
// Each vector encodes a single run with a zero final payload byte.
template<class Decoder, std::size_t count, std::size_t size>
auto check_range_errors(std::array<unsigned char, size> wire) noexcept -> bool
{
  constexpr failure body{ errc::invalid_payload, field::body, 168 };
  constexpr auto end = size - 13U;
  // A nonzero terminal code fails after reconstructing the full run.
  if (!check_bad_native<Decoder, count>(wire, end - 1, 1, body, count)) { return false; }
  // Missing bytes and surplus bytes have a specific location.
  if (!check_bad_native<Decoder, count>(wire, 13, 4, { errc::invalid_payload, field::body, 200 }, 0)
      || !check_bad_native<Decoder, count>(wire,
        13,
        static_cast<unsigned char>(wire.at(13) + 1U),
        { errc::invalid_payload, field::body, end * 8U },
        count)) {
    return false;
  }
  // 0xfffffffe fits inside the initial range but falls outside all 256
  // intervals of width floor(0xffffffff / 256).
  wire.at(22) = wire.at(23) = wire.at(24) = 0xff;
  return check_bad_native<Decoder, count>(wire, 25, 0xfe, body, 0);
}

inline auto native_checks() noexcept -> int
{
  static_assert(ans::decoder_revision == 1);
  // One-symbol models leave the initial states unchanged. CRC32("A" x 32).
  // clang-format off
  constexpr std::array<unsigned char, 44> dan_1{
    0x44, 0x41, 0x4e, 0x31, 0x00, 0x00, 0x00, 0x00, 0x01, 0x20, 0x00, 0x00,
    0x00, 0x04, 0x00, 0x00, 0x00, 0x1e, 0x6f, 0x31, 0xad, 0x0c, 0x01, 0x00,
    0x41, 0xff, 0x0f, 0x00, 0x00, 0x80, 0x00, 0xff,
  };
  constexpr std::array<unsigned char, 48> dan_2{
    0x44, 0x41, 0x4e, 0x31, 0x00, 0x00, 0x00, 0x00, 0x02, 0x20, 0x00, 0x00,
    0x00, 0x08, 0x00, 0x00, 0x00, 0x1e, 0x6f, 0x31, 0xad, 0x0a, 0x01, 0x00,
    0x41, 0xff, 0x03, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0xff,
  };
  constexpr std::array<unsigned char, 56> dan_3{
    0x44, 0x41, 0x4e, 0x31, 0x00, 0x00, 0x00, 0x00, 0x03, 0x20, 0x00, 0x00,
    0x00, 0x10, 0x00, 0x00, 0x00, 0x1e, 0x6f, 0x31, 0xad, 0x0c, 0x01, 0x00,
    0x41, 0xff, 0x0f, 0x00, 0x00, 0x80, 0x00, 0x00, 0x00, 0x80, 0x00, 0x00,
    0x00, 0x80, 0x00, 0x00, 0x00, 0x80, 0x00, 0xff,
  };
  // clang-format on
  if (!check_native<ans::decoder, 32>(dan_1) || !check_native<ans::decoder, 32>(dan_2)
      || !check_native<ans::decoder, 32>(dan_3)) {
    return 146;
  }
  if (!check_bad_native<ans::decoder, 32>(dan_1, 29, 0, { errc::invalid_payload, field::entropy_state, 216 }, 0)
      || !check_bad_native<ans::decoder, 32>(dan_2, 31, 1, { errc::invalid_payload, field::payload_size, 248 }, 0)
      || !check_bad_native<ans::decoder, 32>(dan_2, 27, 1, { errc::invalid_payload, field::entropy_state, 216 }, 32)
      || !check_bad_native<ans::decoder, 32>(dan_2, 21, 0, { errc::invalid_frame, field::normalized_counts, 168 }, 0)) {
    return 147;
  }
  if (!check_bad_native<ans::decoder, 32>(dan_3, 39, 1, { errc::invalid_payload, field::entropy_state, 312 }, 32)) {
    return 122;
  }
  static_assert(arithmetic::decoder_revision == 1);
  // Four independent tags from test/fixtures/dac1, with zero END fields.
  constexpr std::array<unsigned char, 1> zeros{};
  constexpr std::array<unsigned char, 2> mixed{ 0x69, 0x96 };
  // clang-format off
  constexpr std::array<unsigned char, 45> dac_static_range{
    0x44, 0x41, 0x43, 0x31, 0x00, 0x00, 0x00, 0x00, 0x01, 0x0c, 0x00, 0x00,
    0x00, 0x05, 0x00, 0x00, 0x00, 0x66, 0x43, 0xd1, 0x63, 0x0c, 0x01, 0x00,
    0x41, 0xff, 0x0f, 0x00, 0x00, 0x00, 0x00, 0x00, 0xff
  };
  // clang-format on
  if (!check_native<arithmetic::decoder, 12>(dac_static_range)) { return 141; }
  // clang-format off
  constexpr std::array<unsigned char, 67> dac_adaptive_range{
    0x44, 0x41, 0x43, 0x31, 0x00, 0x00, 0x00, 0x00, 0x02, 0x40, 0x00, 0x00,
    0x00, 0x21, 0x00, 0x00, 0x00, 0x3c, 0x62, 0x4c, 0x41, 0x00, 0x41, 0x41,
    0x40, 0xff, 0xc5, 0xce, 0x2c, 0x96, 0xf2, 0x60, 0x99, 0xff, 0x4b, 0x7f,
    0x73, 0xd6, 0xa9, 0xf3, 0x78, 0xf4, 0x87, 0x72, 0x88, 0x4d, 0x27, 0xe2,
    0x1b, 0xc3, 0x1a, 0xc3, 0x3c, 0xfb, 0xff
  };
  // clang-format on
  if (!check_native<arithmetic::decoder, 64>(dac_adaptive_range)) { return 120; }
  // clang-format off
  constexpr std::array<unsigned char, 43> dac_binary{
    0x44, 0x41, 0x43, 0x31, 0x00, 0x00, 0x00, 0x00, 0x03, 0x40, 0x00, 0x00,
    0x00, 0x05, 0x00, 0x00, 0x00, 0x36, 0x63, 0x8d, 0x75, 0xf6, 0x0f, 0x08,
    0x00, 0x20, 0x00, 0x00, 0x00, 0x00, 0xff
  };
  // clang-format on
  if (!check_native<arithmetic::decoder, 64>(dac_binary, zeros)) { return 143; }
  // clang-format off
  constexpr std::array<unsigned char, 49> dac_context{
    0x44, 0x41, 0x43, 0x31, 0x00, 0x00, 0x00, 0x00, 0x04, 0x40, 0x00, 0x00,
    0x00, 0x0f, 0x00, 0x00, 0x00, 0xdb, 0xc4, 0x55, 0x2b, 0x69, 0x96, 0x5b,
    0x69, 0x62, 0x71, 0xc6, 0x7f, 0x50, 0x13, 0xe0, 0x00, 0x00, 0x00, 0x00,
    0xff
  };
  // clang-format on
  if (!check_native<arithmetic::decoder, 64>(dac_context, mixed)) { return 144; }
  if (!check_bad_native<arithmetic::decoder, 12>(
        dac_static_range, 21, 0, { errc::invalid_frame, field::normalized_counts, 168 }, 0)
      || !check_bad_native<arithmetic::decoder, 12>(
        dac_static_range, 31, 1, { errc::invalid_payload, field::body, 216 }, 12)
      || !check_bad_native<arithmetic::decoder, 64>(
        dac_adaptive_range, 21, 1, { errc::invalid_payload, field::body, 168 }, 0)
      || !check_bad_native<arithmetic::decoder, 64>(
        dac_binary, 29, 1, { errc::invalid_payload, field::padding, 233 }, 64)) {
    return 145;
  }
  // Independent repeat.dah from test/fixtures/adaptive_huffman. The END fields are zero.
  static_assert(adaptive_huffman::decoder_revision == 1);
  // clang-format off
  constexpr std::array<unsigned char, 36> adaptive_huffman_repeat{
    0x44, 0x41, 0x48, 0x31, 0x00, 0x00, 0x00, 0x00, 0x01, 0x06, 0x00, 0x00,
    0x00, 0x02, 0x00, 0x00, 0x00, 0x7e, 0xde, 0x1c, 0xaa, 0x41, 0xf8, 0xff
  };
  // clang-format on
  if (!check_native<adaptive_huffman::decoder, 6>(adaptive_huffman_repeat)) { return 90; }
  if (!check_bad_native<adaptive_huffman::decoder, 6>(
        adaptive_huffman_repeat, 22, 0xf9, { errc::invalid_payload, field::padding, 181 }, 6)) {
    return 95;
  }
  // Independent repeat.d77 from test/fixtures/lz77. The END fields are zero.
  static_assert(lz77::decoder_revision == 1);
  // clang-format off
  constexpr std::array<unsigned char, 39> lz77_repeat{
    0x44, 0x37, 0x37, 0x31, 0x00, 0x00, 0x00, 0x00, 0x01, 0x06, 0x00, 0x00,
    0x00, 0x05, 0x00, 0x00, 0x00, 0x7e, 0xde, 0x1c, 0xaa, 0x02, 0x41, 0x01,
    0x00, 0x02, 0xff
  };
  // clang-format on
  if (!check_native<lz77::decoder, 6>(lz77_repeat)) { return 91; }
  if (!check_bad_native<lz77::decoder, 6>(
        lz77_repeat, 23, 0x02, { errc::invalid_payload, field::match_distance, 184 }, 1)) {
    return 96;
  }
  // Independent repeat.dss from test/fixtures/lzss. The END fields are zero.
  static_assert(lzss::decoder_revision == 1);
  // clang-format off
  constexpr std::array<unsigned char, 38> lzss_repeat{
    0x44, 0x53, 0x53, 0x31, 0x00, 0x00, 0x00, 0x00, 0x01, 0x06, 0x00, 0x00,
    0x00, 0x04, 0x00, 0x00, 0x00, 0x7e, 0xde, 0x1c, 0xaa, 0x01, 0x41, 0x00,
    0x20, 0xff
  };
  // clang-format on
  if (!check_native<lzss::decoder, 6>(lzss_repeat)) { return 92; }
  if (!check_bad_native<lzss::decoder, 6>(
        lzss_repeat, 24, 0x30, { errc::invalid_payload, field::match_length, 196 }, 1)) {
    return 97;
  }
  // Independent repeat.d78 from test/fixtures/lz78. The END fields are zero.
  static_assert(lz78::decoder_revision == 1);
  // clang-format off
  constexpr std::array<unsigned char, 51> lz78_repeat{
    0x44, 0x37, 0x38, 0x31, 0x00, 0x00, 0x00, 0x00, 0x01, 0x12, 0x00, 0x00,
    0x00, 0x11, 0x00, 0x00, 0x00, 0x25, 0xbb, 0x9b, 0xbf, 0x00, 0x00, 0x41,
    0x01, 0x00, 0x41, 0x02, 0x00, 0x41, 0x03, 0x00, 0x41, 0x04, 0x00, 0x41,
    0x03, 0x00, 0xff
  };
  // clang-format on
  if (!check_native<lz78::decoder, 18>(lz78_repeat)) { return 93; }
  if (!check_bad_native<lz78::decoder, 18>(
        lz78_repeat, 36, 0x00, { errc::invalid_payload, field::dictionary, 288 }, 15)) {
    return 98;
  }
  // Independent repeat.dlw from test/fixtures/lzw. The END fields are zero.
  static_assert(lzw::decoder_revision == 1);
  // clang-format off
  constexpr std::array<unsigned char, 39> lzw_repeat{
    0x44, 0x4c, 0x57, 0x31, 0x00, 0x00, 0x00, 0x00, 0x01, 0x06, 0x00, 0x00,
    0x00, 0x05, 0x00, 0x00, 0x00, 0x7e, 0xde, 0x1c, 0xaa, 0x04, 0x11, 0x00,
    0x10, 0x10, 0xff
  };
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
  // 32 ASCII A bytes, calculated by test/fixtures/models/generate.py. The END fields are zero.
  static_assert(context_range::decoder_revision == 1);
  // clang-format off
  constexpr std::array<unsigned char, 57> context_range_repeat{
    0x44, 0x43, 0x52, 0x31, 0x00, 0x00, 0x00, 0x00, 0x01, 0x20, 0x00, 0x00,
    0x00, 0x17, 0x00, 0x00, 0x00, 0x1e, 0x6f, 0x31, 0xad, 0x00, 0x41, 0x41,
    0x40, 0xff, 0xff, 0xc5, 0xce, 0x2c, 0x96, 0xf2, 0x60, 0x99, 0xff, 0x4b,
    0x7f, 0x73, 0xd6, 0xa9, 0xe1, 0x7b, 0xff, 0x00, 0xff
  };
  // clang-format on
  if (!check_native<context_range::decoder, 32>(context_range_repeat)) { return 106; }
  // clang-format off
  constexpr std::array<unsigned char, 57> context_range_second{
    0x44, 0x43, 0x52, 0x31, 0x00, 0x00, 0x00, 0x00, 0x02, 0x20, 0x00, 0x00,
    0x00, 0x17, 0x00, 0x00, 0x00, 0x1e, 0x6f, 0x31, 0xad, 0x00, 0x41, 0x41,
    0x40, 0xff, 0xff, 0xff, 0xc5, 0xce, 0x2c, 0x96, 0xf2, 0x60, 0x99, 0xff,
    0x4b, 0x7f, 0x73, 0xd6, 0xa9, 0x4d, 0x84, 0x7c, 0xff
  };
  // clang-format on
  if (!check_native<context_range::decoder, 32>(context_range_second)) { return 106; }
  if (!check_bad_native<context_range::decoder, 32>(
        context_range_repeat, 21, 1, { errc::invalid_payload, field::body, 168 }, 0)) {
    return 111;
  }
  if (!check_range_errors<context_range::decoder, 32>(context_range_repeat)) { return 111; }
  // Independent repeat.dpp from test/fixtures/ppm. The END fields are zero.
  static_assert(ppm::decoder_revision == 1);
  // clang-format off
  constexpr std::array<unsigned char, 40> ppm_repeat{
    0x44, 0x50, 0x50, 0x31, 0x00, 0x00, 0x00, 0x00, 0x01, 0x10, 0x00, 0x00,
    0x00, 0x06, 0x00, 0x00, 0x00, 0x0b, 0x57, 0x04, 0xbb, 0x00, 0x40, 0xff,
    0xff, 0xbf, 0x00, 0xff
  };
  // clang-format on
  if (!check_native<ppm::decoder, 16>(ppm_repeat)) { return 107; }
  if (!check_bad_native<ppm::decoder, 16>(ppm_repeat, 21, 1, { errc::invalid_payload, field::body, 168 }, 0)) {
    return 112;
  }
  if (!check_range_errors<ppm::decoder, 16>(ppm_repeat)) { return 112; }
  // 32 ASCII A bytes, calculated by test/fixtures/models/generate.py. The END fields are zero.
  static_assert(ppm3::decoder_revision == 1);
  // clang-format off
  constexpr std::array<unsigned char, 40> ppm3_repeat{
    0x44, 0x50, 0x43, 0x31, 0x00, 0x00, 0x00, 0x00, 0x01, 0x20, 0x00, 0x00,
    0x00, 0x06, 0x00, 0x00, 0x00, 0x1e, 0x6f, 0x31, 0xad, 0x00, 0x40, 0xff,
    0xff, 0xbf, 0x00, 0xff
  };
  // clang-format on
  if (!check_native<ppm3::decoder, 32>(ppm3_repeat)) { return 108; }
  // Repeated 01011 forces a choice between symbols with unequal weights.
  // The range endpoints differ for method C and method D.
  constexpr std::array<unsigned char, 5> weighted{ 0, 1, 0, 1, 1 };
  // clang-format off
  constexpr std::array<unsigned char, 45> ppm3_second{
    0x44, 0x50, 0x43, 0x31, 0x00, 0x00, 0x00, 0x00, 0x02, 0x28, 0x00, 0x00,
    0x00, 0x0b, 0x00, 0x00, 0x00, 0xe7, 0xad, 0xe3, 0x1f, 0x00, 0x00, 0x80,
    0x08, 0x6e, 0x01, 0xa4, 0x77, 0x44, 0xec, 0x0c, 0xff
  };
  // clang-format on
  if (!check_native<ppm3::decoder, 40>(ppm3_second, weighted)) { return 108; }
  if (!check_bad_native<ppm3::decoder, 32>(ppm3_repeat, 21, 1, { errc::invalid_payload, field::body, 168 }, 0)) {
    return 113;
  }
  if (!check_range_errors<ppm3::decoder, 32>(ppm3_repeat)) { return 113; }
  // Independent binary.dfe from test/fixtures/fse. The END fields are zero.
  static_assert(fse::decoder_revision == 1);
  // clang-format off
  constexpr std::array<unsigned char, 48> fse_binary{
    0x44, 0x46, 0x45, 0x31, 0x00, 0x00, 0x00, 0x00, 0x01, 0x40, 0x00, 0x00,
    0x00, 0x0e, 0x00, 0x00, 0x00, 0xcf, 0xbb, 0x16, 0xcf, 0x15, 0xe0, 0xff,
    0x10, 0x55, 0x55, 0x55, 0x55, 0x55, 0x55, 0xd5, 0x05, 0x00, 0x04, 0xff
  };
  // clang-format on
  constexpr std::array<unsigned char, 2> alternating{ 0, 1 };
  if (!check_native<fse::decoder, 64>(fse_binary, alternating)) { return 109; }
  if (!check_bad_native<fse::decoder, 64>(
        fse_binary, 21, 8, { errc::invalid_payload, field::normalized_counts, 168 }, 0)) {
    return 114;
  }
  if (!check_bad_native<fse::decoder, 64>(fse_binary, 34, 0, { errc::invalid_payload, field::entropy_state, 272 }, 0)) {
    return 114;
  }
  return 0;
}

// NOLINTEND(cppcoreguidelines-avoid-magic-numbers,readability-magic-numbers)
}// namespace dacoexec::test
#endif
