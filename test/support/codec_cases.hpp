// Shared test and benchmark inventory, including C++-only DAC1 modes. Empty magic denotes an external stream.
#ifndef DACOEXEC_TEST_CODEC_CASES_HPP
#define DACOEXEC_TEST_CODEC_CASES_HPP
#include "archive_cases.hpp"
#include "encode_cases.hpp"
#include "lz_cases.hpp"
#include "stream_cases.hpp"
#include <cstddef>
#include <cstdint>
#include <dacoexec/adaptive_huffman.hpp>
#include <dacoexec/adaptive_huffman_decoder.hpp>
#include <dacoexec/ans.hpp>
#include <dacoexec/ans_decoder.hpp>
#include <dacoexec/arithmetic.hpp>
#include <dacoexec/arithmetic_decoder.hpp>
#include <dacoexec/bwt_rle.hpp>
#include <dacoexec/bwt_rle_decoder.hpp>
#include <dacoexec/bzip2.hpp>
#include <dacoexec/context_range.hpp>
#include <dacoexec/context_range_decoder.hpp>
#include <dacoexec/deflate.hpp>
#include <dacoexec/fse.hpp>
#include <dacoexec/fse_decoder.hpp>
#include <dacoexec/gzip.hpp>
#include <dacoexec/huffman.hpp>
#include <dacoexec/lz4.hpp>
#include <dacoexec/lz77.hpp>
#include <dacoexec/lz77_decoder.hpp>
#include <dacoexec/lz78.hpp>
#include <dacoexec/lz78_decoder.hpp>
#include <dacoexec/lzss.hpp>
#include <dacoexec/lzss_decoder.hpp>
#include <dacoexec/lzw.hpp>
#include <dacoexec/lzw_decoder.hpp>
#include <dacoexec/ppm.hpp>
#include <dacoexec/ppm3.hpp>
#include <dacoexec/ppm3_decoder.hpp>
#include <dacoexec/ppm_decoder.hpp>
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
// Retain the decoder type so the allocation probe can provide its own scratch.
template<class Decoder> struct archive_reader
{
  using decoder_type = Decoder;

  auto operator()(auto &wire, auto &sink, typename Decoder::limits_type limits) const -> result<archive_counts>
  { return read_archive<Decoder>(wire, sink, limits); }
};

template<class Decoder> struct lz_reader
{
  using stream_type = Decoder;

  auto operator()(auto &wire, auto &sink, typename Decoder::limits_type limits) const -> result<stream_counts>
  { return read_lz<Decoder>(wire, sink, limits); }
};

template<class Source, class WireSink, class Archive, class PlainSink> void for_each_codec(auto const &visit)
{
  visit("huffman",
    "DHF1",
    encode_checked<huffman::encode_options, Source, WireSink>,
    archive_reader<huffman::decoder>{},
    huffman::encode_options{});
  visit("rans",
    "DAN1",
    encode_checked<ans::encode_options, Source, WireSink>,
    archive_reader<ans::decoder>{},
    ans::encode_options{ .coder_ = ans::entropy_coder::rans });
  visit("rans4",
    "DAN1",
    encode_checked<ans::encode_options, Source, WireSink>,
    archive_reader<ans::decoder>{},
    ans::encode_options{ .coder_ = ans::entropy_coder::rans4 });
  visit("tans",
    "DAN1",
    encode_checked<ans::encode_options, Source, WireSink>,
    archive_reader<ans::decoder>{},
    ans::encode_options{ .coder_ = ans::entropy_coder::tans });
  visit("arithmetic",
    "DAC1",
    encode_checked<arithmetic::encode_options, Source, WireSink>,
    archive_reader<arithmetic::decoder>{},
    arithmetic::encode_options{});
  using coder = arithmetic::entropy_coder;
  for (auto const &[name, mode] : { std::pair{ "adaptive-range", coder::adaptive_range },
         std::pair{ "binary", coder::binary },
         std::pair{ "context-binary", coder::context_binary } }) {
    visit(name,
      "DAC1",
      encode_checked<arithmetic::encode_options, Source, WireSink>,
      archive_reader<arithmetic::decoder>{},
      arithmetic::encode_options{ .coder_ = mode });
  }
  visit("rle",
    "DRL1",
    encode_checked<rle::encode_options, Source, WireSink>,
    archive_reader<rle::decoder>{},
    rle::encode_options{});
  visit("lz77",
    "D771",
    encode_checked<lz77::encode_options, Source, WireSink>,
    archive_reader<lz77::decoder>{},
    lz77::encode_options{});
  visit("lzss",
    "DSS1",
    encode_checked<lzss::encode_options, Source, WireSink>,
    archive_reader<lzss::decoder>{},
    lzss::encode_options{});
  visit("adaptive-huffman",
    "DAH1",
    encode_checked<adaptive_huffman::encode_options, Source, WireSink>,
    archive_reader<adaptive_huffman::decoder>{},
    adaptive_huffman::encode_options{});
  visit("lz78",
    "D781",
    encode_checked<lz78::encode_options, Source, WireSink>,
    archive_reader<lz78::decoder>{},
    lz78::encode_options{});
  visit("lzw",
    "DLW1",
    encode_checked<lzw::encode_options, Source, WireSink>,
    archive_reader<lzw::decoder>{},
    lzw::encode_options{});
  visit("bwt-rle",
    "DBR1",
    encode_checked<bwt_rle::encode_options, Source, WireSink>,
    archive_reader<bwt_rle::decoder>{},
    bwt_rle::encode_options{});
  visit("ppm",
    "DPP1",
    encode_checked<ppm::encode_options, Source, WireSink>,
    archive_reader<ppm::decoder>{},
    ppm::encode_options{});
  visit("ppm-d",
    "DPC1",
    encode_checked<ppm3::encode_options, Source, WireSink>,
    archive_reader<ppm3::decoder>{},
    ppm3::encode_options{ .coder_ = ppm3::entropy_coder::ppm_d });
  visit("ppm-c",
    "DPC1",
    encode_checked<ppm3::encode_options, Source, WireSink>,
    archive_reader<ppm3::decoder>{},
    ppm3::encode_options{ .coder_ = ppm3::entropy_coder::ppm_c });
  visit("range2",
    "DCR1",
    encode_checked<context_range::encode_options, Source, WireSink>,
    archive_reader<context_range::decoder>{},
    context_range::encode_options{ .coder_ = context_range::entropy_coder::range2 });
  visit("range1",
    "DCR1",
    encode_checked<context_range::encode_options, Source, WireSink>,
    archive_reader<context_range::decoder>{},
    context_range::encode_options{ .coder_ = context_range::entropy_coder::range1 });
  visit("fse",
    "DFE1",
    encode_checked<fse::encode_options, Source, WireSink>,
    archive_reader<fse::decoder>{},
    fse::encode_options{});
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
  visit(
    "lz4", "", encode_checked<lz4::encode_options, Source, WireSink>, lz_reader<lz4::decoder>{}, lz4::encode_options{});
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
