# Native encoding

Include the encoder header for the chosen stream codec and call `encode`
with two callbacks. Include the format umbrella, e.g. `<dacoexec/rle.hpp>`,
when also decoding. The common types live in `<dacoexec/encoder.hpp>`.
The encoder borrows the callbacks until it returns. Each page is valid
only during its callback.

| Namespace | Header | Default block size in bytes unless specified | Maximum | Completed units |
| --- | --- | ---: | ---: | --- |
| `adaptive_huffman` | `<dacoexec/adaptive_huffman/encoder.hpp>` | 1048576 | 16777216 | `frames_` |
| `lz77` | `<dacoexec/lz77/encoder.hpp>` | 1048576 | 16777216 | `frames_` |
| `lzss` | `<dacoexec/lzss/encoder.hpp>` | 1048576 | 16777216 | `frames_` |
| `lz78` | `<dacoexec/lz78/encoder.hpp>` | 1048576 | 16777216 | `frames_` |
| `lzw` | `<dacoexec/lzw/encoder.hpp>` | 1048576 | 16777216 | `frames_` |
| `bwt_rle` | `<dacoexec/bwt_rle/encoder.hpp>` | 1048576 | 16777216 | `frames_` |
| `context_range` | `<dacoexec/context_range/encoder.hpp>` | 1048576 | 16777216 | `frames_` |
| `ppm` | `<dacoexec/ppm/encoder.hpp>` | 1048576 | 16777216 | `frames_` |
| `ppm3` | `<dacoexec/ppm3/encoder.hpp>` | 1048576 | 16777216 | `frames_` |
| `fse` | `<dacoexec/fse/encoder.hpp>` | 1048576 | 16777216 | `frames_` |
| `ans` | `<dacoexec/ans/encoder.hpp>` | 1048576 | 16777216 | `frames_` |
| `arithmetic` | `<dacoexec/arithmetic/encoder.hpp>` | 1048576 | 16777216 | `frames_` |
| `huffman` | `<dacoexec/huffman/encoder.hpp>` | 1048576 | 16777216 | `frames_` |
| `rle` | `<dacoexec/rle/encoder.hpp>` | 1048576 | 16777216 | `frames_` |
| `deflate` | `<dacoexec/deflate/encoder.hpp>` | 65535 | 65535 | `blocks_` |
| `zlib` | `<dacoexec/zlib/encoder.hpp>` | 65535 | 65535 | `blocks_` |
| `lzf` | `<dacoexec/lzf/encoder.hpp>` | One block, 16777216 input cap | Caller cap and container capacity | `blocks_` |
| [`zstd`](zstd.md) | `<dacoexec/zstd/encoder.hpp>` | 131072 | 131072 | `blocks_` and `frames_` |
| [`lzma2`](xz.md) | `<dacoexec/lzma2/encoder.hpp>` | 65536 | 65536 | `blocks_` (chunks) and `frames_` |
| [`xz`](xz.md) | `<dacoexec/xz/encoder.hpp>` | 1048576 | 1048576 | `blocks_` and `frames_` |
| [`brotli`](brotli.md) | `<dacoexec/brotli/encoder.hpp>` | 65536 | 65536 | `blocks_` (including the end marker) and `frames_` |
| [`flac`](flac.md) | `<dacoexec/flac/encoder.hpp>` | 4096 sample frames | 65535 sample frames | `frames_` |
| [`lzma`](lzma.md) | `<dacoexec/lzma/encoder.hpp>` | 65536 | 65536 | `blocks_` and `frames_` |
| `lz4` | `<dacoexec/lz4/encoder.hpp>` | 65536 | 4194304 | `blocks_` and `frames_` |
| `snappy` | `<dacoexec/snappy/encoder.hpp>` | 65536 | 65536 | `blocks_` and `frames_` |
| `bzip2` | `<dacoexec/bzip2/encoder.hpp>` | 900000 | 900000 | `blocks_` and `members_` |
| `gzip` | `<dacoexec/gzip/encoder.hpp>` | 65535 | 65535 | `blocks_` and `members_` |

[7z](seven_zip.md#writing) accepts files with immutable byte spans and
measures non-solid folders before writing the header and streams.
[ZIP](zip.md#writing) accepts successive sources with Store or Deflate.
[TAR](tar.md#writing) requires known file lengths. All three support
nonseekable output callbacks.

[TIFF](tiff.md#writing) accepts one image view or a span of pages and
an output callback. The writer emits 64-row strips by default and
reports accepted strips or tiles in `blocks_` and pages in `frames_`.

[FLAC](flac.md) requires at least 16 sample frames per configured block.
The last block can be shorter. Its PCM view overload computes the
total and MD5 before writing STREAMINFO. The callback overload accepts
packed signed PCM and can write both fields as unknown.

[bzip2](bzip2.md) selects the post-RLE block capacity with `level_`
from 1 through 9, in units of 100000 bytes. It writes one member.
Input and output caps apply to plaintext and wire bytes respectively.

[LZ4](lz4.md) permits the four standard block maxima. LZ4 and
[Snappy](snappy.md) also provide `encode_block` with
`block_encode_options` for one raw block. [LZF](lzf.md) supplies only
the raw operation, named `encode`. These raw operations collect input
through EOF, subject to a 16 MiB default input cap. They report one
block even for empty input. Their limits apply to the entire block.

```cpp
#include <algorithm>
#include <array>
#include <dacoexec/rle/encoder.hpp>
#include <span>
#include <vector>

int main()
{
  constexpr std::array text{'A', 'A', 'A', 'A'};
  std::span<std::byte const> input = std::as_bytes(std::span(text));
  std::vector<std::byte> wire;
  auto source = [&](std::span<std::byte> page) -> dacoexec::read_result {
    auto part = input.first(std::min(page.size(), input.size()));
    std::ranges::copy(part, page.begin());
    input = input.subspan(part.size());
    return {.count_ = part.size(), .final_ = input.empty()};
  };
  auto sink = [&](std::span<std::byte const> bytes) -> dacoexec::write_result {
    wire.insert(wire.end(), bytes.begin(), bytes.end());
    return {.accepted_ = bytes.size()};
  };
  auto encoded = dacoexec::rle::encode(source, sink,
      {.block_size_ = 4, .max_input_bytes_ = 4, .max_output_bytes_ = 36});
  if (encoded.error_if()) { return 1; }
  auto const &stats = *encoded.value_if();
  if (stats.status_ == dacoexec::encode_status::cancelled) { return 2; }
  return stats.input_bytes_ == text.size() && stats.output_bytes_ == wire.size() ? 0 : 3;
}
```

A source fills a nonempty page and returns its byte count. It may signal
EOF with the last bytes or on a separate read. A zero-byte read without
EOF or failure is invalid. The sink reports the exact accepted prefix.
Both counts refer to the original span, even if a callback takes its
span by reference and reassigns it.
Either callback can set `failed_` and retain details for its caller. A
short write or reported failure stops immediately with `io_error`. No
accepted prefix is replayed. A count larger than the offered span gives
`invalid_argument`. Unexpected callback exceptions and allocation failures
propagate to the host. Native encoding can allocate.

The native archive, LZ4, Snappy, Zstandard, LZMA, LZMA2, XZ, Brotli and DEFLATE-family encoders accept a positive `block_size_`
within the table bounds. Invalid sizes fail before any callback. For these
encoders, `max_input_bytes_` and `max_output_bytes_` default to `UINT64_MAX`.
The output budget includes all framing. Exceeding either cap gives
`input_limit_exceeded` or
`output_limit_exceeded` respectively. When EOF is unknown the source can
be asked for one excess byte to distinguish exact input from overflow.

Optionally pass a `std::stop_token` as the fourth argument. A request
observed before starting, between reads or at a block boundary returns
statistics with status `cancelled`. Input counts include bytes already
read. Output counts include only bytes accepted by the sink. Only
`encode_status::complete` certifies the encoded stream. Publish a file
only after successful completion, flush and close.

Raw DEFLATE, zlib, gzip, Zstandard and LZMA read up to one byte beyond a block to decide
whether it is final. Even an empty stream has one final block. A complete
gzip run writes a single member. A cancelled run can have an incomplete
block or trailer on the wire. Discard that output. LZMA counts input
pages in `blocks_` and emits one continuous stream across all pages.
LZMA2 and XZ also use one-byte lookahead. Both write one stream and
count zero chunks or blocks on empty input.
Brotli uses the same lookahead and includes its final empty meta-block
in `blocks_`, even for empty input.

Raw DEFLATE, zlib and gzip can also [report block choices](tracing.md#native-encoder-decisions)
before writing each block. This optional callback can suppress later choices
or cancel the encoding.

## Local checks

The [mutation runner](../test/mutation/run.py) rebuilds the
[native fixture](../test/mutation/encoder.cpp) and the exception-disabled
decoder probe separately. Run `CXX=clang++ python3 test/mutation/run.py`
from the Clang shell. The encoder cases check the exact DRL1 output cap,
the DHF1 RAW tie, the final raw block bit, Adler-32 and CRC32. They also
check exact independent DAH1, D771, DSS1, D781 and DLW1 frames, raw LZF,
LZ4 and Snappy literals, the LZ4 content checksum, the Snappy stream
identifier and the BZh level and combined CRC. Each mutation has a designated exit code. A failed build or
a different assertion cannot pass the check.

The round-trip fuzzers encode each input twice. One source fills each
page and signals EOF with its last bytes. The other cycles through reads
of 1, 7, 31 and 2 bytes, then reports EOF separately. Wire bytes and
final statistics must agree at the same limits and block size. The DRL1
check runs in `fuzz.cross_codec_round_trip`.

With Python available, the Clang fuzz build registers
`fuzz.deflate_encoder_reference`, `fuzz.zlib_encoder_reference` and
`fuzz.gzip_encoder_reference`. Each runs after its round-trip fuzzer and
replays both committed and generated inputs at block sizes 257 and 4096.
The [host comparison](../fuzz_test/encoder_reference.py) independently
checks the plaintext, exact end of each stream, wrapper headers and
trailers with Python zlib. It also checks concatenated output with Python
gzip and requires the expected number of members.

### Native release comparison

The standalone benchmark uses the [decoder baseline](strict-decoding.md#throughput-baseline)
corpus of one MiB of 32-byte runs, cycling through values 0–250. It passes
a single-pass reader and a counting destination, checks completion and
counts C++ allocation attempts. It measures the median of five batches
of five encodes per codec with default options.

```sh
clang++ -std=c++20 -O3 -DNDEBUG -Iinclude benchmarks/encode_baseline.cpp \
  test/support/peak_allocations.cpp -o out/encode-baseline
out/encode-baseline
```

The release comparison used `12b61b1` as the baseline on a
Linux x86-64 Intel Core i5-12450H using the locked Clang 22.1.5 shell.
Both binaries ran without sanitizers on CPU 5. After warmup, two repeat comparisons
alternated the order of the binaries. The table gives the median of
the resulting six benchmark runs for each binary.
The baseline used the same byte vector, counting sink and batch sizes.

| Codec | Before MiB/s | Native MiB/s | Wire bytes | Allocations before / native | Peak bytes before / native |
| --- | ---: | ---: | ---: | ---: | ---: |
| DRL1 | 190.58 | 958.32 | 65570 | 11 / 2 | 2105432 / 2105344 |
| Raw DEFLATE | 22.84 | 23.12 | 7280 | 13179 / 13179 | 1969431 / 1969432 |
| zlib | 21.18 | 21.16 | 7286 | 13179 / 13179 | 1969431 / 1969432 |
| gzip | 21.43 | 22.03 | 7298 | 13179 / 13179 | 1969431 / 1969432 |

The first comparison shortly after the test builds suggested a 23% loss
for zlib and 10% for gzip. Even the unchanged baseline varied from 12 to
21 MiB/s for zlib and 11 to 22 MiB/s for gzip. Neither loss repeated in
the two follow-up comparisons after the host load dropped. The extra byte
of peak storage in each DEFLATE encoder holds the lookahead byte. DRL1
reuses a packet buffer and stages input directly into its block.

GCC 16.2.0 and Clang 22.1.5 passed the native suites, including CLI
interoperability, header probes, installed and embedded consumers and
the tenfold streaming memory check. Clang also exercised the optional
execution build. Clang libFuzzer with ASan and UBSan passed 900 seconds
each for the cross-codec, raw DEFLATE, zlib, gzip and bzip2 round trips
and the BWT-RLE and bzip2 decoder targets. Both mutation passes caught
all fourteen changes at their designated assertions. MSVC and Apple Clang
remain unverified.
