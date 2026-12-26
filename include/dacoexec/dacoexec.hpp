//! \file
//! Dependency-free supported API. Optional parallel compression is in execution.hpp.
#ifndef DACOEXEC_DACOEXEC_HPP
#define DACOEXEC_DACOEXEC_HPP
#include <dacoexec/adaptive_huffman.hpp>
#include <dacoexec/ans.hpp>
#include <dacoexec/arithmetic.hpp>
#include <dacoexec/bit.hpp>
#include <dacoexec/brotli.hpp>// IWYU pragma: export
#include <dacoexec/bwt.hpp>
#include <dacoexec/bwt_rle.hpp>
#include <dacoexec/bzip2.hpp>// IWYU pragma: export
#include <dacoexec/context_range.hpp>
#include <dacoexec/deflate.hpp>
#include <dacoexec/deflate_decoder.hpp>
#include <dacoexec/encoder.hpp>// IWYU pragma: export
#include <dacoexec/error.hpp>
#include <dacoexec/flac.hpp>// IWYU pragma: export
#include <dacoexec/fse.hpp>
#include <dacoexec/gif.hpp>// IWYU pragma: export
#include <dacoexec/gzip.hpp>// IWYU pragma: export
#include <dacoexec/gzip_decoder.hpp>// IWYU pragma: export
#include <dacoexec/huffman.hpp>
#include <dacoexec/huffman_decoder.hpp>
#include <dacoexec/image.hpp>// IWYU pragma: export
#include <dacoexec/integer.hpp>// IWYU pragma: export
#include <dacoexec/lz4.hpp>
#include <dacoexec/lz77.hpp>
#include <dacoexec/lz78.hpp>
#include <dacoexec/lzf.hpp>
#include <dacoexec/lzma.hpp>// IWYU pragma: export
#include <dacoexec/lzma2.hpp>// IWYU pragma: export
#include <dacoexec/lzss.hpp>
#include <dacoexec/lzw.hpp>
#include <dacoexec/mtf.hpp>
#include <dacoexec/numeric.hpp>// IWYU pragma: export
#include <dacoexec/packing.hpp>// IWYU pragma: export
#include <dacoexec/png.hpp>// IWYU pragma: export
#include <dacoexec/ppm.hpp>
#include <dacoexec/ppm3.hpp>
#include <dacoexec/qoi.hpp>// IWYU pragma: export
#include <dacoexec/rle.hpp>
#include <dacoexec/rle_decoder.hpp>// IWYU pragma: export
#include <dacoexec/seven_zip.hpp>// IWYU pragma: export
#include <dacoexec/snappy.hpp>
#include <dacoexec/tar.hpp>// IWYU pragma: export
#include <dacoexec/tiff.hpp>// IWYU pragma: export
#include <dacoexec/timeseries.hpp>// IWYU pragma: export
#include <dacoexec/views.hpp>
#include <dacoexec/xz.hpp>// IWYU pragma: export
#include <dacoexec/zip.hpp>// IWYU pragma: export
#include <dacoexec/zlib.hpp>// IWYU pragma: export
#include <dacoexec/zlib_decoder.hpp>// IWYU pragma: export
#include <dacoexec/zstd.hpp>// IWYU pragma: export

#endif// DACOEXEC_DACOEXEC_HPP
