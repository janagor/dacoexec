#include <dacoexec/adaptive_huffman.hpp>
#include <dacoexec/ans.hpp>
#include <dacoexec/arithmetic.hpp>
#include <dacoexec/bwt.hpp>
#include <dacoexec/bwt_rle.hpp>
#include <dacoexec/bzip2.hpp>
#include <dacoexec/context_range.hpp>
#include <dacoexec/fse.hpp>
#include <dacoexec/huffman.hpp>
#include <dacoexec/lz4.hpp>
#include <dacoexec/lz77.hpp>
#include <dacoexec/lz78.hpp>
#include <dacoexec/lzf.hpp>
#include <dacoexec/lzss.hpp>
#include <dacoexec/lzw.hpp>
#include <dacoexec/ppm.hpp>
#include <dacoexec/ppm3.hpp>
#include <dacoexec/snappy.hpp>
// Native encoder decisions and wire bytes for targeted single-site mutations.
#include "../fixtures/encode.hpp"
#include <algorithm>
#include <array>
#include <cstddef>
#include <dacoexec/deflate.hpp>
#include <dacoexec/encoder.hpp>
#include <dacoexec/gzip.hpp>
#include <dacoexec/rle.hpp>
#include <dacoexec/trace.hpp>
#include <dacoexec/views.hpp>
#include <dacoexec/zlib.hpp>
#include <span>
#include <vector>

namespace {
auto matches(auto options, auto const &expected) -> bool
{
  constexpr std::array input{ std::byte{ 'A' } };
  std::vector<std::byte> wire;
  options.max_output_bytes_ = expected.size();
  return encode_fixture(input, wire, options).has_value()
         && std::ranges::equal(wire, std::as_bytes(std::span(expected)));
}
}// namespace

auto main() -> int
try {
  {
    constexpr int block_failure = 109;
    constexpr std::array input{ std::byte{ 1 }, std::byte{} };
    auto const parts = dacoexec::views::blocks(1);
    if (!parts.has_value()) { return block_failure; }
    auto blocks = input | *parts.value_if();
    if ((*blocks.begin()).size() != 1) { return block_failure; }
  }
  {
    constexpr int bwt_failure = 102;
    constexpr std::array input{ std::byte{ 1 }, std::byte{} };
    std::array<std::byte, 2> column{};
    auto const row = dacoexec::bwt::transform(input, column);
    if (!row.has_value() || *row.value_if() != 1 || column != input) { return bwt_failure; }
  }
  constexpr int exact_limit_failure = 61;
  constexpr int raw_failure = 62;
  constexpr int adler_failure = 63;
  constexpr int crc_failure = 64;
  constexpr int position_failure = 65;
  constexpr int bzip2_failure = 121;
  // A three-byte run saves one byte, exactly filling a 36-byte archive.
  constexpr auto repeat = std::byte{ 'A' };
  constexpr std::array input{ repeat, repeat, repeat };
  constexpr std::size_t exact = 36;
  std::vector<std::byte> wire;
  if (!encode_fixture(input, wire, dacoexec::rle::encode_options{ .max_output_bytes_ = exact }).has_value()
      || wire.size() != exact) {
    return exact_limit_failure;
  }
  // Run the shared budget check before codec-specific exact-size cases.
  constexpr std::array<unsigned char, 37> bzh{ 0x42,
    0x5a,
    0x68,
    0x31,
    0x31,
    0x41,
    0x59,
    0x26,
    0x53,
    0x59,
    0x81,
    0xb0,
    0x2d,
    0x8b,
    0x0,
    0x0,
    0x0,
    0x4,
    0x0,
    0x20,
    0x0,
    0x20,
    0x0,
    0x21,
    0x18,
    0x46,
    0x82,
    0xee,
    0x48,
    0xa7,
    0xa,
    0x12,
    0x10,
    0x36,
    0x5,
    0xb1,
    0x60 };
  if (!matches(dacoexec::bzip2::encode_options{ .level_ = 1 }, bzh)) { return bzip2_failure; }
  constexpr std::array<unsigned char, 2> lzf{ 0, 0x41 };
  if (!matches(dacoexec::lzf::encode_options{}, lzf)) { return 124; }
  constexpr std::array<unsigned char, 2> lz4_raw{ 0x10, 0x41 };
  if (!matches(dacoexec::lz4::block_encode_options{}, lz4_raw)) { return 80; }
  {
    constexpr std::array<unsigned char, 15> empty{
      0x04, 0x22, 0x4d, 0x18, 0x64, 0x40, 0xa7, 0, 0, 0, 0, 5, 0x5d, 0xcc, 2
    };
    std::vector<std::byte> bytes;
    if (!encode_fixture({}, bytes, dacoexec::lz4::encode_options{}).has_value()
        || !std::ranges::equal(bytes, std::as_bytes(std::span(empty)))) {
      return 81;
    }
  }
  constexpr std::array<unsigned char, 3> snappy_raw{ 1, 0, 0x41 };
  if (!matches(dacoexec::snappy::block_encode_options{}, snappy_raw)) { return 82; }
  {
    constexpr std::array<unsigned char, 10> empty{ 0xff, 6, 0, 0, 0x73, 0x4e, 0x61, 0x50, 0x70, 0x59 };
    std::vector<std::byte> bytes;
    if (!encode_fixture({}, bytes, dacoexec::snappy::encode_options{}).has_value()
        || !std::ranges::equal(bytes, std::as_bytes(std::span(empty)))) {
      return 83;
    }
  }
  // Fixed block for 'A', then the same bytes with RFC 1950 and RFC 1952 framing.
  constexpr std::array<unsigned char, 3> raw{ 0x73, 4, 0 };
  constexpr std::array<unsigned char, 9> zlib{ 0x78, 0x9c, 0x73, 4, 0, 0, 0x42, 0, 0x42 };
  constexpr std::array<unsigned char, 21> gzip{
    0x1f, 0x8b, 8, 0, 0, 0, 0, 0, 0, 0xff, 0x73, 4, 0, 0x8b, 0x9e, 0xd9, 0xd3, 1, 0, 0, 0
  };
  if (!matches(dacoexec::deflate::encode_options{}, raw)) { return raw_failure; }
  if (!matches(dacoexec::zlib::encode_options{}, zlib)) { return adler_failure; }
  if (!matches(dacoexec::gzip::encode_options{}, gzip)) { return crc_failure; }
  constexpr unsigned gzip_payload_bit = 80;
  auto source = [](std::span<std::byte>) -> dacoexec::read_result { return { .final_ = true }; };
  auto sink = [](std::span<std::byte const> bytes) -> dacoexec::write_result { return { .accepted_ = bytes.size() }; };
  unsigned choices = 0;
  auto observe = [&](dacoexec::trace::choice const &decision) noexcept -> dacoexec::trace::control {
    if (decision.bit_offset_ == gzip_payload_bit && decision.source_ == dacoexec::trace::interval{}) { ++choices; }
    return dacoexec::trace::control::proceed;
  };
  if (!dacoexec::gzip::encode(source, sink, {}, observe).has_value() || choices != 1) { return position_failure; }
  // 293 one-bit symbols need 37 payload bytes. Including the 256 widths
  // gives an exact tie and the writer must preserve the RAW representation.
  constexpr int tie_failure = 66;
  constexpr std::size_t tie_size = 293;
  constexpr std::size_t first_tag = 8;
  std::array<std::byte, tie_size> singleton{};
  wire.clear();
  if (!encode_fixture(singleton, wire, dacoexec::huffman::encode_options{}).has_value() || wire.size() <= first_tag
      || wire.at(first_tag) != std::byte{}) {
    return tie_failure;
  }
  {
    // Independent DAH1 repeat frame, including a zero-filled END.
    constexpr int incorrect_adaptive_huffman = 100;
    // clang-format off
    constexpr std::array<unsigned char, 36> expected{
      0x44, 0x41, 0x48, 0x31, 0x00, 0x00, 0x00, 0x00, 0x01, 0x06, 0x00, 0x00,
      0x00, 0x02, 0x00, 0x00, 0x00, 0x7e, 0xde, 0x1c, 0xaa, 0x41, 0xf8, 0xff
    };
    // clang-format on
    std::array<std::byte, 6> plain{};
    plain.fill(repeat);
    wire.clear();
    if (!encode_fixture(plain, wire, dacoexec::adaptive_huffman::encode_options{}).has_value()
        || !std::ranges::equal(wire, std::as_bytes(std::span(expected)))) {
      return incorrect_adaptive_huffman;
    }
  }
  {
    // Independent D771 repeat frame, including a zero-filled END.
    constexpr int incorrect_lz77 = 101;
    // clang-format off
    constexpr std::array<unsigned char, 39> expected{
      0x44, 0x37, 0x37, 0x31, 0x00, 0x00, 0x00, 0x00, 0x01, 0x06, 0x00, 0x00,
      0x00, 0x05, 0x00, 0x00, 0x00, 0x7e, 0xde, 0x1c, 0xaa, 0x02, 0x41, 0x01,
      0x00, 0x02, 0xff
    };
    // clang-format on
    std::array<std::byte, 6> plain{};
    plain.fill(repeat);
    wire.clear();
    if (!encode_fixture(plain, wire, dacoexec::lz77::encode_options{}).has_value()
        || !std::ranges::equal(wire, std::as_bytes(std::span(expected)))) {
      return incorrect_lz77;
    }
  }
  {
    // Independent DSS1 repeat frame, including a zero-filled END.
    constexpr int incorrect_lzss = 102;
    // clang-format off
    constexpr std::array<unsigned char, 38> expected{
      0x44, 0x53, 0x53, 0x31, 0x00, 0x00, 0x00, 0x00, 0x01, 0x06, 0x00, 0x00,
      0x00, 0x04, 0x00, 0x00, 0x00, 0x7e, 0xde, 0x1c, 0xaa, 0x01, 0x41, 0x00,
      0x20, 0xff
    };
    // clang-format on
    std::array<std::byte, 6> plain{};
    plain.fill(repeat);
    wire.clear();
    if (!encode_fixture(plain, wire, dacoexec::lzss::encode_options{}).has_value()
        || !std::ranges::equal(wire, std::as_bytes(std::span(expected)))) {
      return incorrect_lzss;
    }
  }
  {
    // Independent D781 repeat frame, including a zero-filled END.
    constexpr int incorrect_lz78 = 103;
    // clang-format off
    constexpr std::array<unsigned char, 51> expected{
      0x44, 0x37, 0x38, 0x31, 0x00, 0x00, 0x00, 0x00, 0x01, 0x12, 0x00, 0x00,
      0x00, 0x11, 0x00, 0x00, 0x00, 0x25, 0xbb, 0x9b, 0xbf, 0x00, 0x00, 0x41,
      0x01, 0x00, 0x41, 0x02, 0x00, 0x41, 0x03, 0x00, 0x41, 0x04, 0x00, 0x41,
      0x03, 0x00, 0xff
    };
    // clang-format on
    std::array<std::byte, 18> plain{};
    plain.fill(repeat);
    wire.clear();
    if (!encode_fixture(plain, wire, dacoexec::lz78::encode_options{}).has_value()
        || !std::ranges::equal(wire, std::as_bytes(std::span(expected)))) {
      return incorrect_lz78;
    }
  }
  {
    // Independent DLW1 repeat frame, including a zero-filled END.
    constexpr int incorrect_lzw = 104;
    // clang-format off
    constexpr std::array<unsigned char, 39> expected{
      0x44, 0x4c, 0x57, 0x31, 0x00, 0x00, 0x00, 0x00, 0x01, 0x06, 0x00, 0x00,
      0x00, 0x05, 0x00, 0x00, 0x00, 0x7e, 0xde, 0x1c, 0xaa, 0x04, 0x11, 0x00,
      0x10, 0x10, 0xff
    };
    // clang-format on
    std::array<std::byte, 6> plain{};
    plain.fill(repeat);
    wire.clear();
    if (!encode_fixture(plain, wire, dacoexec::lzw::encode_options{}).has_value()
        || !std::ranges::equal(wire, std::as_bytes(std::span(expected)))) {
      return incorrect_lzw;
    }
  }
  {
    // Independent DBR1 repeat frame, including a zero-filled END.
    constexpr int incorrect_bwt_rle = 115;
    // clang-format off
    constexpr std::array<unsigned char, 42> expected{
      0x44, 0x42, 0x52, 0x31, 0x00, 0x00, 0x00, 0x00, 0x01, 0x09, 0x00, 0x00,
      0x00, 0x08, 0x00, 0x00, 0x00, 0x89, 0xc0, 0x75, 0x33, 0x00, 0x00, 0x00,
      0x00, 0x00, 0x41, 0x85, 0x00, 0xff
    };
    // clang-format on
    constexpr std::size_t plain_size = 9;
    std::array<std::byte, plain_size> plain{};
    plain.fill(repeat);
    wire.clear();
    if (!encode_fixture(plain, wire, dacoexec::bwt_rle::encode_options{}).has_value()
        || !std::ranges::equal(wire, std::as_bytes(std::span(expected)))) {
      return incorrect_bwt_rle;
    }
  }
  {
    // Independent DCR1 32-A frame, including a zero-filled END.
    constexpr int incorrect_context_range = 116;
    // clang-format off
    constexpr std::array<unsigned char, 57> expected{
      0x44, 0x43, 0x52, 0x31, 0x00, 0x00, 0x00, 0x00, 0x01, 0x20, 0x00, 0x00,
      0x00, 0x17, 0x00, 0x00, 0x00, 0x1e, 0x6f, 0x31, 0xad, 0x00, 0x41, 0x41,
      0x40, 0xff, 0xff, 0xc5, 0xce, 0x2c, 0x96, 0xf2, 0x60, 0x99, 0xff, 0x4b,
      0x7f, 0x73, 0xd6, 0xa9, 0xe1, 0x7b, 0xff, 0x00, 0xff
    };
    // clang-format on
    constexpr std::size_t plain_size = 32;
    std::array<std::byte, plain_size> plain{};
    plain.fill(repeat);
    wire.clear();
    if (!encode_fixture(plain, wire, dacoexec::context_range::encode_options{}).has_value()
        || !std::ranges::equal(wire, std::as_bytes(std::span(expected)))) {
      return incorrect_context_range;
    }
  }
  {
    // Independent DPP1 repeat frame, including a zero-filled END.
    constexpr int incorrect_ppm = 117;
    // clang-format off
    constexpr std::array<unsigned char, 40> expected{
      0x44, 0x50, 0x50, 0x31, 0x00, 0x00, 0x00, 0x00, 0x01, 0x10, 0x00, 0x00,
      0x00, 0x06, 0x00, 0x00, 0x00, 0x0b, 0x57, 0x04, 0xbb, 0x00, 0x40, 0xff,
      0xff, 0xbf, 0x00, 0xff
    };
    // clang-format on
    constexpr std::size_t plain_size = 16;
    std::array<std::byte, plain_size> plain{};
    plain.fill(repeat);
    wire.clear();
    if (!encode_fixture(plain, wire, dacoexec::ppm::encode_options{}).has_value()
        || !std::ranges::equal(wire, std::as_bytes(std::span(expected)))) {
      return incorrect_ppm;
    }
  }
  {
    // Independent DPC1 32-A frame, including a zero-filled END.
    constexpr int incorrect_ppm3 = 118;
    // clang-format off
    constexpr std::array<unsigned char, 40> expected{
      0x44, 0x50, 0x43, 0x31, 0x00, 0x00, 0x00, 0x00, 0x01, 0x20, 0x00, 0x00,
      0x00, 0x06, 0x00, 0x00, 0x00, 0x1e, 0x6f, 0x31, 0xad, 0x00, 0x40, 0xff,
      0xff, 0xbf, 0x00, 0xff
    };
    // clang-format on
    constexpr std::size_t plain_size = 32;
    std::array<std::byte, plain_size> plain{};
    plain.fill(repeat);
    wire.clear();
    if (!encode_fixture(plain, wire, dacoexec::ppm3::encode_options{}).has_value()
        || !std::ranges::equal(wire, std::as_bytes(std::span(expected)))) {
      return incorrect_ppm3;
    }
  }
  {
    // Independent DFE1 binary frame, including a zero-filled END.
    constexpr int incorrect_fse = 119;
    // clang-format off
    constexpr std::array<unsigned char, 48> expected{
      0x44, 0x46, 0x45, 0x31, 0x00, 0x00, 0x00, 0x00, 0x01, 0x40, 0x00, 0x00,
      0x00, 0x0e, 0x00, 0x00, 0x00, 0xcf, 0xbb, 0x16, 0xcf, 0x15, 0xe0, 0xff,
      0x10, 0x55, 0x55, 0x55, 0x55, 0x55, 0x55, 0xd5, 0x05, 0x00, 0x04, 0xff
    };
    // clang-format on
    constexpr std::size_t plain_size = 64;
    std::array<std::byte, plain_size> plain{};
    for (std::size_t i = 0; i < plain.size(); ++i) { plain.at(i) = static_cast<std::byte>(i % 2); }
    wire.clear();
    if (!encode_fixture(plain, wire, dacoexec::fse::encode_options{}).has_value()
        || !std::ranges::equal(wire, std::as_bytes(std::span(expected)))) {
      return incorrect_fse;
    }
  }
  {
    // Imported context-mixed.dac freezes the adaptive binary tag and payload.
    constexpr int incorrect_dac = 121;
    // clang-format off
  constexpr std::array<unsigned char,49> expected{
    0x44, 0x41, 0x43, 0x31, 0x00, 0x00, 0x00, 0x00, 0x04, 0x40, 0x00, 0x00,
    0x00, 0x0f, 0x00, 0x00, 0x00, 0xdb, 0xc4, 0x55, 0x2b, 0x69, 0x96, 0x5b,
    0x69, 0x62, 0x71, 0xc6, 0x7f, 0x50, 0x13, 0xe0, 0x00, 0x00, 0x00, 0x00,
    0xff
  };
    // clang-format on
    std::array<std::byte, 64> plain{};
    for (std::size_t index = 0; index < plain.size(); ++index) {
      plain.at(index) = index % 2 == 0 ? std::byte{ 0x69 } : std::byte{ 0x96 };
    }
    wire.clear();
    if (!encode_fixture(plain,
          wire,
          dacoexec::arithmetic::encode_options{ .coder_ = dacoexec::arithmetic::entropy_coder::context_binary })
          .has_value()
        || !std::ranges::equal(wire, std::as_bytes(std::span(expected)))) {
      return incorrect_dac;
    }
  }
  {
    // Independent four-lane fixture from test/fixtures/rans4.
    constexpr int incorrect_dan = 123;
    std::vector<std::byte> plain(4096, std::byte{ 'A' });
    std::vector<std::byte> wire;
    constexpr std::array<unsigned char, 56> expected{ 0x44,
      0x41,
      0x4e,
      0x31,
      0x00,
      0x00,
      0x00,
      0x00,
      0x03,
      0x00,
      0x10,
      0x00,
      0x00,
      0x10,
      0x00,
      0x00,
      0x00,
      0x40,
      0x34,
      0xa6,
      0xfe,
      0x0c,
      0x01,
      0x00,
      0x41,
      0xff,
      0x0f,
      0x00,
      0x00,
      0x80,
      0x00,
      0x00,
      0x00,
      0x80,
      0x00,
      0x00,
      0x00,
      0x80,
      0x00,
      0x00,
      0x00,
      0x80,
      0x00,
      0xff };
    if (!encode_fixture(plain, wire, dacoexec::ans::encode_options{ .coder_ = dacoexec::ans::entropy_coder::rans4 })
          .has_value()
        || !std::ranges::equal(wire, std::as_bytes(std::span(expected)))) {
      return incorrect_dan;
    }
  }
  return 0;
} catch (...) {
  // A host exception is an unexpected failure, never a successful kill.
  return 1;
}
