#include "../decode.hpp"
#include "../encode.hpp"
#include <dacoexec/bit.hpp>
#include <dacoexec/dacoexec.hpp>

#include <cstddef>
#include <cstdint>
#include <iostream>
#include <ranges>
#include <span>
#include <vector>

int main()
{
  // The parent project selects C++23. Embedding dacoexec must not lower it.
  // GCC 12 and Clang 16 report the provisional C++2b value, which is still
  // above the C++20 baseline of 202002L.
#if defined(_MSVC_LANG)
  static_assert(_MSVC_LANG > 202002L);
#else
  static_assert(__cplusplus > 202002L);
#endif
  static_assert(std::ranges::input_range<std::span<std::byte const>>);

  std::vector<std::byte> const input(18, std::byte{ 'A' });
  std::vector<std::byte> scratch(input.size());
  std::vector<std::byte> restored(input.size());
  dacoexec::rle::decoder decoder;
  if (!decoder.reset({ input.size(), input.size() }, scratch).has_value()) { return 1; }
  std::vector<std::byte> rle_wire;
  if (!encode_fixture(input, rle_wire, dacoexec::rle::encode_options{}).has_value()) { return 1; }
  auto const decoded = decoder.step(rle_wire, true, restored, 64);
  if (!decoded.has_value() || *decoded.value_if() != dacoexec::step_status::done || restored != input) { return 1; }
  {
    std::vector<std::byte> wire;
    if (!encode_fixture(input, wire, dacoexec::lz77::encode_options{}).has_value()
        || !decode_fixture<dacoexec::lz77::decoder>(wire, input)) {
      return 1;
    }
  }
  {
    std::vector<std::byte> wire;
    if (!encode_fixture(input, wire, dacoexec::arithmetic::encode_options{}).has_value()
        || !decode_fixture<dacoexec::arithmetic::decoder>(wire, input)) {
      return 1;
    }
  }
  // Verify these APIs through the umbrella header.
  // NOLINTBEGIN(misc-include-cleaner)
  {
    std::vector<std::byte> wire;
    if (!encode_fixture(input, wire, dacoexec::lzss::encode_options{}).has_value()
        || !decode_fixture<dacoexec::lzss::decoder>(wire, input)) {
      return 1;
    }
  }
  {
    std::vector<std::byte> wire;
    if (!encode_fixture(input, wire, dacoexec::adaptive_huffman::encode_options{}).has_value()
        || !decode_fixture<dacoexec::adaptive_huffman::decoder>(wire, input)) {
      return 1;
    }
  }
  {
    std::vector<std::byte> wire;
    if (!encode_fixture(input, wire, dacoexec::lzf::encode_options{}).has_value()
        || !decode_lz_fixture<dacoexec::lzf::decoder>(wire, input, { .expected_size_ = input.size() })) {
      return 1;
    }
  }
  {
    std::vector<std::byte> wire;
    if (!encode_fixture(input, wire, dacoexec::lz4::encode_options{}).has_value()
        || !decode_lz_fixture<dacoexec::lz4::decoder>(wire, input, { .max_output_bytes_ = input.size() })) {
      return 1;
    }
  }
  {
    std::vector<std::byte> wire;
    if (!encode_fixture(input, wire, dacoexec::snappy::encode_options{}).has_value()
        || !decode_lz_fixture<dacoexec::snappy::decoder>(wire, input, { .max_output_bytes_ = input.size() })) {
      return 1;
    }
  }
  {
    std::vector<std::byte> wire;
    if (!encode_fixture(input, wire, dacoexec::lz4::block_encode_options{}).has_value()
        || !decode_lz_fixture<dacoexec::lz4::block_decoder>(wire, input, { .max_output_bytes_ = input.size() })) {
      return 1;
    }
  }
  {
    std::vector<std::byte> wire;
    if (!encode_fixture(input, wire, dacoexec::snappy::block_encode_options{}).has_value()
        || !decode_lz_fixture<dacoexec::snappy::block_decoder>(wire, input, { .max_output_bytes_ = input.size() })) {
      return 1;
    }
  }
  {
    std::vector<std::byte> wire;
    if (!encode_fixture(input, wire, dacoexec::ppm3::encode_options{}).has_value()
        || !decode_fixture<dacoexec::ppm3::decoder>(wire, input)) {
      return 1;
    }
  }
  {
    std::vector<std::byte> wire;
    if (!encode_fixture(input, wire, dacoexec::context_range::encode_options{}).has_value()
        || !decode_fixture<dacoexec::context_range::decoder>(wire, input)) {
      return 1;
    }
  }
  std::vector<std::uint64_t> const words{ 1, 2, 3 };
  std::vector<std::uint64_t> unpacked(words.size());
  constexpr std::size_t frame_header = 9;
  std::vector<std::byte> packed((words.size() * sizeof(std::uint64_t)) + frame_header);
  auto const encoded = dacoexec::packing::encode_for(words, packed);
  if (!encoded.has_value()
      || !dacoexec::packing::decode_for(std::span(packed).first(*encoded.value_if()), words.size(), unpacked)
        .has_value()
      || unpacked != words) {
    return 1;
  }
  namespace ts = dacoexec::timeseries;
  std::vector<ts::sample> const points{
    { .timestamp_ = 1, .value_bits_ = 0 }, { .timestamp_ = 2, .value_bits_ = 1 }, { .timestamp_ = 3, .value_bits_ = 0 }
  };
  std::vector<ts::sample> samples(points.size());
  constexpr std::size_t max_sample_bytes = 19;
  std::vector<std::byte> time_block(points.size() * max_sample_bytes);
  auto const length = ts::encode(points, time_block);
  if (!length.has_value()
      || !ts::decode(std::span(time_block).first(*length.value_if()), points.size(), samples).has_value()
      || samples != points) {
    return 1;
  }
  constexpr std::size_t block_size = 128;
  std::vector<std::byte> const block_input(block_size);
  std::vector<std::byte> four;
  if (!encode_fixture(block_input, four, dacoexec::ans::encode_options{ .coder_ = dacoexec::ans::entropy_coder::rans4 })
        .has_value()
      || !decode_fixture<dacoexec::ans::decoder>(four, block_input)) {
    return 1;
  }
  // NOLINTEND(misc-include-cleaner)
  {
    std::vector<std::byte> wire;
    if (!encode_fixture(input, wire, dacoexec::lz78::encode_options{}).has_value()
        || !decode_fixture<dacoexec::lz78::decoder>(wire, input)) {
      return 1;
    }
  }
  {
    std::vector<std::byte> wire;
    if (!encode_fixture(input, wire, dacoexec::lzw::encode_options{}).has_value()
        || !decode_fixture<dacoexec::lzw::decoder>(wire, input)) {
      return 1;
    }
  }
  {
    std::vector<std::byte> wire;
    if (!encode_fixture(input, wire, dacoexec::bwt_rle::encode_options{}).has_value()
        || !decode_fixture<dacoexec::bwt_rle::decoder>(wire, input)) {
      return 1;
    }
  }
  {
    std::vector<std::byte> wire;
    if (!encode_fixture(input, wire, dacoexec::ppm::encode_options{}).has_value()
        || !decode_fixture<dacoexec::ppm::decoder>(wire, input)) {
      return 1;
    }
  }
  {
    std::vector<std::byte> wire;
    if (!encode_fixture(input, wire, dacoexec::fse::encode_options{}).has_value()
        || !decode_fixture<dacoexec::fse::decoder>(wire, input)) {
      return 1;
    }
  }
  {
    std::vector<std::byte> plain(input.size());
    dacoexec::deflate::decoder stream;
    if (!stream.reset({ .max_output_bytes_ = input.size() }).has_value()) { return 1; }
    std::vector<std::byte> deflate_wire;
    if (!encode_fixture(input, deflate_wire, dacoexec::deflate::encode_options{}).has_value()) { return 1; }
    auto const outcome = stream.step(deflate_wire, true, plain, 512);
    if (!outcome.has_value() || *outcome.value_if() != dacoexec::step_status::done || plain != input) { return 1; }
  }
  {
    std::vector<std::byte> plain(input.size());
    dacoexec::zlib::decoder stream;
    if (!stream.reset({ .max_output_bytes_ = input.size() }).has_value()) { return 1; }
    std::vector<std::byte> zlib_wire;
    if (!encode_fixture(input, zlib_wire, dacoexec::zlib::encode_options{}).has_value()) { return 1; }
    auto const outcome = stream.step(zlib_wire, true, plain, 512);
    if (!outcome.has_value() || *outcome.value_if() != dacoexec::step_status::done || plain != input) { return 1; }
  }
  std::vector<std::byte> bzip2_wire;
  if (!encode_fixture(input, bzip2_wire, dacoexec::bzip2::encode_options{ .level_ = 1 }).has_value()
      || !decode_lz_fixture<dacoexec::bzip2::decoder>(
        bzip2_wire, input, { .max_output_bytes_ = input.size(), .max_level_ = 1 })) {
    return 1;
  }
  {
    std::vector<std::byte> plain(input.size());
    dacoexec::gzip::decoder stream;
    if (!stream.reset({ .max_output_bytes_ = input.size() }).has_value()) { return 1; }
    std::vector<std::byte> gzip_wire;
    if (!encode_fixture(input, gzip_wire, dacoexec::gzip::encode_options{}).has_value()) { return 1; }
    auto const outcome = stream.step(gzip_wire, true, plain, 512);
    if (!outcome.has_value() || *outcome.value_if() != dacoexec::step_status::done || plain != input) { return 1; }
  }
  // NOLINTBEGIN(misc-include-cleaner) Verify umbrella imports.
  if (!dacoexec::mtf::encode(input, restored).has_value() || !dacoexec::mtf::decode(restored, restored).has_value()
      || restored != input) {
    return 1;
  }
  if (!dacoexec::numeric::byte_shuffle(input, 2, scratch).has_value()
      || !dacoexec::numeric::byte_unshuffle(scratch, 2, restored).has_value() || restored != input) {
    return 1;
  }

  constexpr unsigned byte_bits = 8;
  dacoexec::bit_reader reader;
  if (!reader.reset(input, byte_bits).has_value()) { return 1; }
  auto const number = dacoexec::integer::read_varint(reader);
  if (!number.has_value() || *number.value_if() != 'A') { return 1; }

  std::vector<std::byte> column(input.size());
  auto const row = dacoexec::bwt::transform(input, column);
  if (!row.has_value()) { return 1; }
  scratch.resize(dacoexec::bwt::workspace_size(input.size()));
  if (!dacoexec::bwt::inverse(column, *row.value_if(), restored, scratch).has_value() || restored != input) {
    return 1;
  }

  // NOLINTEND(misc-include-cleaner)
  std::cout << "dacoexec subproject consumer ok\n";
  return 0;
}
