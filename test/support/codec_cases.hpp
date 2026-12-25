#include "encode_cases.hpp"
// Shared test and benchmark inventory, including C++-only DAC1 modes. Empty magic denotes an external stream.
#ifndef DACOEXEC_TEST_CODEC_CASES_HPP
#define DACOEXEC_TEST_CODEC_CASES_HPP
#include "../../src/decoder_driver.hpp"
#include "stream_cases.hpp"
#include <cstddef>
#include <cstdint>
#include <dacoexec/adaptive_huffman.hpp>
#include <dacoexec/ans.hpp>
#include <dacoexec/arithmetic.hpp>
#include <dacoexec/bwt_rle.hpp>
#include <dacoexec/bzip2.hpp>
#include <dacoexec/context_range.hpp>
#include <dacoexec/deflate.hpp>
#include <dacoexec/fse.hpp>
#include <dacoexec/gzip.hpp>
#include <dacoexec/huffman.hpp>
#include <dacoexec/lz4.hpp>
#include <dacoexec/lz77.hpp>
#include <dacoexec/lz78.hpp>
#include <dacoexec/lzss.hpp>
#include <dacoexec/lzw.hpp>
#include <dacoexec/ppm.hpp>
#include <dacoexec/ppm3.hpp>
#include <dacoexec/result.hpp>
#include <dacoexec/rle.hpp>
#include <dacoexec/rle_decoder.hpp>
#include <dacoexec/snappy.hpp>
#include <dacoexec/zlib.hpp>
#include <span>
#include <stdexcept>
#include <vector>

#include <utility>

namespace dacoexec::test {
struct archive_counts
{
  std::uint64_t input_bytes_;
  std::uint64_t output_bytes_;
  std::uint64_t frames_;
};

// Fixture hosts own the workspace and the sink. Bad input remains a result
// so negative tests can inspect the precise diagnostic.
template<class Archive, class Sink>
auto read_rle_with_scratch(Archive &wire, Sink &sink, rle::limits limits, std::span<std::byte> scratch)
  -> result<archive_counts>
{
  using outcome = result<archive_counts>;
  rle::decoder decoder;
  auto const reset = decoder.reset(limits, scratch);
  if (auto const *error = reset.error_if()) { return outcome::fail(*error); }
  client::range_reader pages(wire);
  auto const status = client::drive(decoder, pages, sink);
  if (auto const *error = status.error_if()) { return outcome::fail(*error); }
  auto const progress = decoder.progress();
  if (!progress.complete_) { throw std::logic_error("Unexpected cancellation"); }
  return outcome::success({ progress.input_bytes_, progress.delivered_bytes_, progress.frames_ });
}

template<class Archive, class Sink>
auto read_rle(Archive &wire, Sink &sink, rle::limits limits) -> result<archive_counts>
{
  std::vector<std::byte> scratch(limits.max_frame_size_);
  return read_rle_with_scratch(wire, sink, limits, scratch);
}

template<class Source, class WireSink, class Archive, class PlainSink> void for_each_codec(auto const &visit)
{
  visit("huffman",
    "DHF1",
    huffman::compress_stream<Source &, WireSink &>,
    huffman::decompress_stream<Archive &, PlainSink &>,
    huffman::stream_options{});
  visit("rans",
    "DAN1",
    ans::compress_stream<Source &, WireSink &>,
    ans::decompress_stream<Archive &, PlainSink &>,
    ans::stream_options{ .coder_ = ans::entropy_coder::rans });
  visit("rans4",
    "DAN1",
    ans::compress_stream<Source &, WireSink &>,
    ans::decompress_stream<Archive &, PlainSink &>,
    ans::stream_options{ .coder_ = ans::entropy_coder::rans4 });
  visit("tans",
    "DAN1",
    ans::compress_stream<Source &, WireSink &>,
    ans::decompress_stream<Archive &, PlainSink &>,
    ans::stream_options{ .coder_ = ans::entropy_coder::tans });
  visit("arithmetic",
    "DAC1",
    arithmetic::compress_stream<Source &, WireSink &>,
    arithmetic::decompress_stream<Archive &, PlainSink &>,
    arithmetic::stream_options{});
  using coder = arithmetic::entropy_coder;
  for (auto const &[name, mode] : { std::pair{ "adaptive-range", coder::adaptive_range },
         std::pair{ "binary", coder::binary },
         std::pair{ "context-binary", coder::context_binary } }) {
    visit(name,
      "DAC1",
      arithmetic::compress_stream<Source &, WireSink &>,
      arithmetic::decompress_stream<Archive &, PlainSink &>,
      arithmetic::stream_options{ .coder_ = mode });
  }
  visit("rle",
    "DRL1",
    encode_checked<rle::encode_options, Source, WireSink>,
    read_rle<Archive, PlainSink>,
    rle::encode_options{});
  visit("lz77",
    "D771",
    lz77::compress_stream<Source &, WireSink &>,
    lz77::decompress_stream<Archive &, PlainSink &>,
    lz77::stream_options{});
  visit("lzss",
    "DSS1",
    lzss::compress_stream<Source &, WireSink &>,
    lzss::decompress_stream<Archive &, PlainSink &>,
    lzss::stream_options{});
  visit("adaptive-huffman",
    "DAH1",
    adaptive_huffman::compress_stream<Source &, WireSink &>,
    adaptive_huffman::decompress_stream<Archive &, PlainSink &>,
    adaptive_huffman::stream_options{});
  visit("lz78",
    "D781",
    lz78::compress_stream<Source &, WireSink &>,
    lz78::decompress_stream<Archive &, PlainSink &>,
    lz78::stream_options{});
  visit("lzw",
    "DLW1",
    lzw::compress_stream<Source &, WireSink &>,
    lzw::decompress_stream<Archive &, PlainSink &>,
    lzw::stream_options{});
  visit("bwt-rle",
    "DBR1",
    bwt_rle::compress_stream<Source &, WireSink &>,
    bwt_rle::decompress_stream<Archive &, PlainSink &>,
    bwt_rle::stream_options{});
  visit("ppm",
    "DPP1",
    ppm::compress_stream<Source &, WireSink &>,
    ppm::decompress_stream<Archive &, PlainSink &>,
    ppm::stream_options{});
  visit("ppm-d",
    "DPC1",
    ppm3::compress_stream<Source &, WireSink &>,
    ppm3::decompress_stream<Archive &, PlainSink &>,
    ppm3::stream_options{ .coder_ = ppm3::entropy_coder::ppm_d });
  visit("ppm-c",
    "DPC1",
    ppm3::compress_stream<Source &, WireSink &>,
    ppm3::decompress_stream<Archive &, PlainSink &>,
    ppm3::stream_options{ .coder_ = ppm3::entropy_coder::ppm_c });
  visit("range2",
    "DCR1",
    context_range::compress_stream<Source &, WireSink &>,
    context_range::decompress_stream<Archive &, PlainSink &>,
    context_range::stream_options{ .coder_ = context_range::entropy_coder::range2 });
  visit("range1",
    "DCR1",
    context_range::compress_stream<Source &, WireSink &>,
    context_range::decompress_stream<Archive &, PlainSink &>,
    context_range::stream_options{ .coder_ = context_range::entropy_coder::range1 });
  visit("fse",
    "DFE1",
    fse::compress_stream<Source &, WireSink &>,
    fse::decompress_stream<Archive &, PlainSink &>,
    fse::stream_options{});
  visit("deflate",
    "",
    encode_checked<deflate::encode_options, Source, WireSink>,
    read_stream<deflate::decoder, Archive &, PlainSink &>,
    deflate::encode_options{});
  visit("zlib",
    "",
    encode_checked<zlib::encode_options, Source, WireSink>,
    read_stream<zlib::decoder, Archive &, PlainSink &>,
    zlib::encode_options{});
  visit("gzip",
    "",
    encode_checked<gzip::encode_options, Source, WireSink>,
    read_stream<gzip::decoder, Archive &, PlainSink &>,
    gzip::encode_options{});
  visit("lz4",
    "",
    lz4::compress_stream<Source &, WireSink &>,
    lz4::decompress_stream<Archive &, PlainSink &>,
    lz4::stream_options{});
  visit("snappy",
    "",
    snappy::compress_stream<Source &, WireSink &>,
    snappy::decompress_stream<Archive &, PlainSink &>,
    snappy::stream_options{});
  visit("bzip2",
    "",
    bzip2::compress_stream<Source &, WireSink &>,
    bzip2::decompress_stream<Archive &, PlainSink &>,
    bzip2::stream_options{});
}
}// namespace dacoexec::test
#endif
