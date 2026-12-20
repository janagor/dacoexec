# Phase-two codec matrix

[Five samples per direction](codec-matrix-v2.json) cover 218 pairs of
operations. The [first release matrix](codec-matrix.md) remains available.
The five byte inputs match that run exactly. This report adds typed
workloads and measures separate costs for raw blocks and complete streams.
The numbers describe one machine and these distributions. Throughput
varied appreciably. In 232 of 436 directional cases the coefficient of
variation for bytes per second was at least 10%. Treat small differences
between medians with caution.

## Support and compatibility

The [native registry](archive-formats.md#registry) documents the exact
frame layout. The [pairing test](../test/cross_codec_archive_tests.cpp)
ran 441 writer/reader combinations across 14 magic values. Each writer
selected a compressed frame on the alternating-run input. All compatible
readers decoded single and mixed profiles. All foreign native magic
values failed before a write. Native frames reset state, check CRC32
before publication and require one END followed by EOF.

| Public header stem | Magic | Profile names in the tables |
| --- | --- | --- |
| huffman | DHF1 | huffman |
| adaptive_huffman | DAH1 | adaptive-huffman |
| ans | DAN1 | rans, tans, rans4 |
| arithmetic | DAC1 | arithmetic, adaptive-range, binary, context-binary |
| rle | DRL1 | rle |
| lz77 | D771 | lz77 |
| lzss | DSS1 | lzss |
| lz78 | D781 | lz78 |
| lzw | DLW1 | lzw |
| bwt_rle | DBR1 | bwt-rle |
| context_range | DCR1 | range1, range2 |
| ppm3 | DPC1 | ppm-c, ppm-d |
| ppm | DPP1 | ppm |
| fse | DFE1 | fse |

The CLI exposes 18 native selectors. Only static range (`arithmetic`)
is available from the four DAC1 profiles there. The six other selectors
require explicit formats on decode. All 24 pairs of [CLI examples](../README.md#cli)
ran against the help inventory. The CLI keeps the destination intact on
failure, even when a streaming sink could already have received bytes.
The [phase-one manifest](../test/fixtures/native-v1.sha256) verified all
56 native fixtures against `e0ff897`. Negative external tests target
specific bad headers and wrapper/payload combinations. Different raw
formats can accept the same bytes.

### Live references

The stream and raw block comparisons checked decoded bytes both ways.
The typed oracles compared codewords. CPython 3.13.13 used zlib 1.3.2.
Go 1.27.3 used the modules pinned in the test tree. See the [release
configuration](../test/interop/README.md) for reproduction. Reference
libraries remain test dependencies.

| API or profile | Oracle | Accepted profile and limits |
| --- | --- | --- |
| [deflate](deflate.md) | Python zlib with negative window bits | One bare stream, stored, fixed and dynamic blocks. No wrapper, checksum or trailing stream. |
| [zlib](zlib.md) | Python zlib | One RFC 1950 stream, Adler-32. No preset dictionary or trailing bytes. |
| [gzip](gzip.md) | Python gzip and zlib | Concatenated complete members including optional fields and FHCRC. CRC32 and ISIZE per member. No trailing junk or zero padding. |
| [lzf](lzf.md) | liblzf `fb25820c3c0aeafd127956ae6c115063b47e459a` | One externally delimited and sized block. C++ only. |
| [lz4](lz4.md) | liblz4 1.10.0, `ebb370ca83af193212df4dcbadcc5d87bc0de2f0` | Raw blocks in C++. Concatenated frames with independent or linked blocks, optional size and XXH32 checksums, skippable frames. No dictionary ID or legacy magic. |
| [snappy](snappy.md) | Go Snappy 1.0.0 | Raw blocks in C++. Repeated stream identifiers, masked CRC32C, optional skippable chunks. Unknown mandatory chunks fail. Empty framed input ran C++ to Go only because the empty Go writer produces no identifier. |
| [bzip2](bzip2.md) | Python bz2 and [pinned bzip2 1.0.8](../test/fixtures/bzip2/README.md) | Concatenated BZh1–9, block and combined CRCs. No randomized blocks or trailing junk. |
| [fse](fse.md) | Standalone FSE `9f30e0918f87bd835fa040d922a208d7b219e50b` | Only compressed DFE1 bodies. Reader logs 5–12, writer log 10. No Zstandard frame support. |
| [integer](integer.md), [packing](packing.md) | Python integer oracle and InfluxDB 1.8.10 | Scalar codewords and Simple-8b words. Callers own sequence boundaries. |

The remaining typed headers are [numeric](numeric.md) and
[timeseries](timeseries.md). The byte transforms use `bwt.hpp` and
`mtf.hpp`. The umbrella `dacoexec.hpp`, `bit.hpp`, `error.hpp`, `views.hpp`
and optional `execution.hpp` provide shared facilities. Their behavior
is tested separately from the sequential operation timings. The build
checks all 32 public headers independently with execution enabled.

## Reading the tables

- Both rates use original bytes per elapsed second, in MiB/s. M/s denotes
  millions of values per second, or millions of timestamp/value pairs
  per second. Transform columns time the forward and inverse operations.
  Every row uses the median of five single operations in each direction.
- Ratio divides emitted bytes by original bytes. Complete streams include
  framing, metadata and checksums. RAW % counts native RAW frames, stored
  LZ4 blocks or stored Snappy data chunks. A dash means no comparable
  fallback tag. The raw RFC 1951 stream and its wrappers can choose
  stored DEFLATE blocks as part of ordinary block selection.
- Peak B measures additional live requested bytes via ordinary and aligned
  C++ allocation during the timed operation. This includes temporary owned
  results. The timed operation also copies them to preallocated caller
  buffers. The probe adds time. Stack storage, allocator bookkeeping,
  caller buffers and harness state are excluded. A zero heap reading can
  accompany sizable stack storage such as DEFLATE history.
- Byte samples process 1 MiB with 32768-byte blocks. LZ4 frames instead
  use 65536 bytes. BZh9 uses a 900000-byte limit after first RLE. Other
  options use library defaults for the selected profile. Raw block rows
  retain 32 encoded lengths outside the payload. LZF also needs the known
  32768-byte output count. BWT retains a 32-bit primary index per block.
- Each typed case processes 32768 items in one call or scalar loop.
  The original size is eight bytes per word and 16 per sample. Counts
  and span sizes are external. Scalar codes also need the valid bit
  length. Bits per item include final zero padding. VarInt is ULEB128.
  Exp-Golomb uses order zero. Packing widths from the untimed maximum
  are 1, 16, 20 and 60 for constant, monotone, clustered and entropy.
  Frame-of-reference includes bases and widths per 128 words. Simple-8b
  includes selectors. Shuffle element width is eight bytes.
- Fixture generation, preparing inputs for decoding and comparing every
  recovered byte, word or sample against the original happen outside timing.

## What changed the result

- Every native profile selected RAW on uniform bytes. The archive still
  costs 437 extra bytes (8 + 32 × 13 + 13). PPM-C and PPM-D each spent
  about five seconds trying to compress that MiB before discarding their
  candidates. The very high RAW decode rates on those rows measure frame
  verification and copying. They say little about model decoding.
- On constant input, rANS4 used 1141 bytes and scalar rANS used 757.
  The difference is three extra four-byte states across 32 frames.
  FSE stores a singleton alphabet as RAW. These results depend on both
  block size and the distribution.
- BZh9 encoded the periodic MiB in 125 bytes. Its much larger block
  budget groups rotations from many repeats together. The encoder used
  15300000 live heap bytes while sorting. Repetition in the text
  fixture also favors DEFLATE, which can retain prior copies of the
  document in its 32 KiB history window.
- On clustered integers the local base in each 128-word frame leaves
  four-bit offsets. The 9-byte header costs 0.5625 bits per value here.
  Fixed packing uses 20 bits per word across the entire sample. On high
  entropy values a Simple-8b selector can need a whole 64-bit word per
  value, even when fixed packing uses only 60 bits.
- The time-series cases use identical jittered timestamps. Holding the
  value constant permits a one-bit repeat code after the first sample.
  An increment of one in the bit representation creates small XORs but
  still needs controls and significant bits. Changing values therefore
  cost more even though both series stay close to 1.0.

## Validation and gaps

Both [Debug test configurations](../README_building.md) passed before
measurement. With execution disabled 547 tests passed, with execution
enabled 592 passed. Both included install and subproject consumers,
public headers, the 12 release and interop tests, memory and CLI.
The native pairing test passed 966 assertions. All 95 Clang libFuzzer
campaigns and corpus replays passed under ASan and UBSan with 30-second
campaigns, sanitizer recovery off and leak detection disabled. Changed
C++ lines passed targeted clang-tidy with analyzer checks disabled.
Formatting, GCC 16 and libc++ 16 syntax checks passed.

The [memory test](archive-formats.md#streaming-regression-ceilings) compared
8 and 128 repetitions for two patterns in all 27 stream profiles. Neither
direction grew with stream length. With BZh1 noise, encoding peaked at
1700000 bytes and decoding at 604568 bytes. The separate 45900000-byte
BZh9 run measured 15300000 and 5402569 bytes, within the respective
[17B and 6B budgets](bzip2.md#work-and-storage) plus 64 KiB.
Bounded 8192-item probes included a 65536-byte result for numeric
transforms, 155648 bytes for encoded time series (19 per sample)
and 131072 bytes for decoded samples. The raw LZF, LZ4 and Snappy
probes decoded 8192 bytes using one result allocation apiece.

To repeat the build gates, use the [reference options](../test/interop/README.md)
with the following Debug settings and the two execution values. The
local build used cached dependencies and pointed liblz4 and liblzf to
`out/pr24-lz4` and `out/pr23-liblzf`. Use the Clang fuzz shell for
the second group.

```sh
for execution in OFF ON; do
  dir="out/phase2-$execution"
  cmake -S . -B "$dir" -G Ninja -DCMAKE_BUILD_TYPE=Debug \
    -Ddacoexec_BUILD_EXECUTION="$execution" -Ddacoexec_BUILD_TESTS=ON -Ddacoexec_BUILD_CLI=ON \
    -Ddacoexec_INSTALL=ON -Ddacoexec_TEST_INSTALL_CONSUMER=ON -Ddacoexec_TEST_SUBPROJECT_CONSUMER=ON \
    -Ddacoexec_LIBLZ4_SOURCE_DIR="$PWD/out/pr24-lz4" -Ddacoexec_LIBLZF_SOURCE_DIR="$PWD/out/pr23-liblzf" \
    -Ddacoexec_BZIP2_EXECUTABLE="$PWD/out/bzip2-1.0.8/bzip2" -Ddacoexec_TEST_FSE=ON \
    -Ddacoexec_TEST_GO_SNAPPY=ON -Ddacoexec_TEST_GO_SIMPLE8B=ON -Ddacoexec_REQUIRE_RELEASE_INTEROP=ON
  cmake --build "$dir" -j2
  ctest --test-dir "$dir" -j3 --output-on-failure --no-tests=error
done
cmake --preset unixlike-clang-fuzz -Ddacoexec_FUZZ_SECONDS=30 -DCMAKE_EXPORT_COMPILE_COMMANDS=ON
cmake --build out/build/unixlike-clang-fuzz -j2
ASAN_OPTIONS=detect_leaks=0 ctest --test-dir out/build/unixlike-clang-fuzz -L fuzz -j6 --output-on-failure --no-tests=error
```

Local checks exclude native MSVC and macOS, hosted CI, TSan, optional
multi-GiB probes and scheduled five-minute fuzz campaigns. The timings
cover single-threaded in-memory operations. They cannot establish
a general speed or size ranking.

## Measurement environment

- Measured revision `5a2a123fcfe367bdccd41bd97ac4e577495aceb4` on
  2026-12-20 with a clean tracked tree. The baseline for this PR was
  `b897286483677dc076a71d0a80b944ddf2fbe013`.
- NixOS x86-64, Linux 6.18.68, host jg, Intel Core i5-12450H,
  12 logical CPUs. One thread pinned to logical CPU 2. CPU frequency
  scaling was enabled with the powersave governor. Background scheduling
  and clock changes can affect timings. No simultaneous project tests,
  builds or lint jobs ran during measurement.
- Clang 22.1.5, CMake 4.1.2, Ninja, Google Benchmark 1.9.5 at
  `192ef10025eb2c4cdd392bc502f0c852196baa48`. Release preset with
  `-O3 -DNDEBUG -std=c++20 -DBENCHMARK_STATIC_DEFINE` and
  `DACOEXEC_MATRIX_TEXT` pointing to README_design.md. No IPO or
  sanitizers. Diagnostic flags were
  `-fcolor-diagnostics -Wall -Wextra -Wshadow -Wnon-virtual-dtor -Wold-style-cast -Wcast-align -Wunused -Woverloaded-virtual -Wpedantic -Wconversion -Wnull-dereference -Wdouble-promotion -Wformat=2 -Wimplicit-fallthrough -Werror`.
- JSON SHA-256 `69c25d4664268450c0985be2f94b442fcf4aae94f2f48446702542e9fd13acbc`.

```sh
cmake --preset unixlike-clang-bench -DCMAKE_EXPORT_COMPILE_COMMANDS=ON
cmake --build out/build/unixlike-clang-bench --target dacoexec_codec_matrix -j2
matrix=out/build/unixlike-clang-bench/benchmarks/dacoexec_codec_matrix
"$matrix" --dump-inputs out/matrix-v2-inputs
(cd out/matrix-v2-inputs && sha256sum --check ../../benchmarks/matrix-inputs.sha256)
taskset -c 2 "$matrix" --benchmark_context="revision=$(git rev-parse HEAD),affinity=2" \
  --benchmark_repetitions=5 --benchmark_out=out/codec-matrix-v2.json --benchmark_out_format=json
python3 benchmarks/matrix_report.py out/codec-matrix-v2.json --inputs out/matrix-v2-inputs >out/tables.md
```

[Verification instructions](../benchmarks/README.md#release-codec-matrix)
explain how to recheck the published report. The verifier expects all
436 directional cases and rejects duplicated or missing samples. It
compares the medians recomputed from 2180 samples with the reported
aggregates before rendering these tables.

### Inputs

The [byte generator](../benchmarks/codec_matrix.cpp) truncates repeats
of zeros, ASCII `abracadabra` and the 7704-byte design guide to 1 MiB.
The guide SHA-256 is `58fca7a0137fd28311f83bfbc8ce1b5e3d8133233631579c3a7a0f05573d22b1`.
Uniform uses the low byte of each MT19937 draw. Skewed emits zero unless
a draw is divisible by 16, then uses the low byte of the next draw.

[Typed inputs](../benchmarks/matrix_typed.cpp) use MT19937-64.
Each random input restarts its generator with seed 1729, including
the byte datasets. For zero-based i, unsigned cases are one, i + 1,
1 + 4096 × floor(i / 128) + (draw mod 16), and 1 + (draw mod (2^60 − 1)).
Signed monotone subtracts 16384, while the other signed cases negate
odd values. Timestamps accumulate 998 + (draw mod 5) from zero.
Repeated values use bits 0x3ff0000000000000. Changing values add i
to those bits. The hashes use little-endian 64-bit words and
timestamp then value bits for paired samples.

| Export | SHA-256 |
| --- | --- |
| changing | `1717bedf5944ebebcac750e07dce2bee6aae84c03441c90c5846350553081221` |
| constant | `30e14955ebf1352266dc2ff8067e68104607e750abb9d3b36582b8af909fcb58` |
| i64-clustered | `4306954a968b0a24f374e9f4570eee76e6d839cda481c5635b52f32d6d28edcf` |
| i64-constant | `3b874d3ba46c638fc3094f8e92fb744ca974893873f8885f54e23760f9b6311b` |
| i64-entropy | `e5b9f076829346cee8c9e28f40deeba2da48ba53c9c129366990516fc03504f4` |
| i64-monotone | `1a21686f80fea6d6bbf9f1eb70435ba6df91636e6c2855d52561e664d793ad51` |
| periodic | `48ace7b390b34eebfb8c38102bbd665d826fc465d4d1490f9bd43e37a29c937a` |
| repeated | `eecadb0f4a614fd16e02959494a819cb71492e89a448a686e13a4d441a732374` |
| skewed | `0757e348ee1f055bc49b0d306f89a73bc3b3ff0d54bb103196fb8d4376be5a67` |
| text | `b294b67222576ca7cd2f81bef8a52bd23fc5760c6a5769c7ad2e0514406eb41c` |
| u64-clustered | `f2fd55cfba5ace93ba71cd0d1ae1d7a1a0dafed22f79059959fe7619e06bffcf` |
| u64-constant | `5d13d4f5eabdb8645983b02dfd86438b77115918b5d2ec8c40ba3355c8a80dc1` |
| u64-entropy | `9b1480ed500af1bbda380ee4fb20bc47f486dc68f87e2b40014e37fa80613c7f` |
| u64-monotone | `76a2f86baf23eee94a2f7c41aa06f1dc78d48dadadb65f0c6c3c64457e3496b9` |
| uniform | `a6d3e12191ff0c04e937fa449b8ae2b7d89b5fe4a4bad5017a099a25ee884d87` |

## Measurements

### Native archives

| Input | Operation | Encode MiB/s | Decode MiB/s | Encode peak B | Decode peak B | Ratio | RAW % |
| --- | --- | ---: | ---: | ---: | ---: | ---: | ---: |
| constant | huffman | 40.46 | 100.57 | 49,248 | 40,400 | 0.133229 | 0.000 |
| constant | adaptive-huffman | 62.57 | 82.15 | 65,665 | 36,993 | 0.125447 | 0.000 |
| constant | rans | 110.70 | 141.43 | 49,248 | 39,052 | 0.000722 | 0.000 |
| constant | rans4 | 69.04 | 234.86 | 49,248 | 39,064 | 0.001088 | 0.000 |
| constant | tans | 109.02 | 160.00 | 49,248 | 41,104 | 0.000844 | 0.000 |
| constant | arithmetic | 57.91 | 28.52 | 49,248 | 34,973 | 0.000752 | 0.000 |
| constant | adaptive-range | 23.36 | 14.89 | 49,248 | 35,242 | 0.008779 | 0.000 |
| constant | binary | 18.35 | 15.45 | 49,248 | 34,984 | 0.001027 | 0.000 |
| constant | context-binary | 13.19 | 11.11 | 49,248 | 34,987 | 0.000997 | 0.000 |
| constant | rle | 267.80 | 326.38 | 65,888 | 33,402 | 0.015859 | 0.000 |
| constant | lz77 | 103.38 | 195.33 | 331,920 | 33,296 | 0.012624 | 0.000 |
| constant | lzss | 85.89 | 184.37 | 102,544 | 36,767 | 0.118550 | 0.000 |
| constant | lz78 | 32.11 | 158.83 | 141,368 | 45,399 | 0.023824 | 0.000 |
| constant | lzw | 30.92 | 173.62 | 92,216 | 57,856 | 0.012136 | 0.000 |
| constant | bwt-rle | 26.60 | 99.77 | 557,152 | 197,246 | 0.015981 | 0.000 |
| constant | range1 | 97.32 | 71.24 | 49,248 | 33,687 | 0.008809 | 0.000 |
| constant | range2 | 95.77 | 69.53 | 49,248 | 36,252 | 0.008840 | 0.000 |
| constant | ppm-c | 42.05 | 33.44 | 49,248 | 36,600 | 0.000661 | 0.000 |
| constant | ppm-d | 42.40 | 34.26 | 49,248 | 36,600 | 0.000661 | 0.000 |
| constant | ppm | 48.63 | 38.17 | 49,248 | 36,024 | 0.000661 | 0.000 |
| constant | fse | 170.86 | 215.03 | 49,248 | 32,896 | 1.000417 | 100.000 |
| periodic | huffman | 55.71 | 87.69 | 49,248 | 44,869 | 0.269612 | 0.000 |
| periodic | adaptive-huffman | 33.82 | 52.91 | 65,665 | 42,583 | 0.285369 | 0.000 |
| periodic | rans | 97.37 | 135.61 | 57,440 | 47,409 | 0.256124 | 0.000 |
| periodic | rans4 | 135.45 | 211.12 | 57,440 | 47,420 | 0.256459 | 0.000 |
| periodic | tans | 91.34 | 155.54 | 63,766 | 49,462 | 0.256276 | 0.000 |
| periodic | arithmetic | 90.82 | 28.88 | 57,440 | 43,330 | 0.256154 | 0.000 |
| periodic | adaptive-range | 36.56 | 18.77 | 57,440 | 43,596 | 0.263722 | 0.000 |
| periodic | binary | 5.47 | 7.92 | 82,016 | 66,955 | 0.976705 | 0.000 |
| periodic | context-binary | 8.48 | 9.74 | 57,440 | 44,554 | 0.292933 | 0.000 |
| periodic | rle | 224.35 | 243.29 | 65,888 | 32,896 | 1.000417 | 100.000 |
| periodic | lz77 | 90.43 | 266.26 | 332,304 | 33,307 | 0.012905 | 0.000 |
| periodic | lzss | 66.67 | 231.57 | 102,928 | 36,776 | 0.118791 | 0.000 |
| periodic | lz78 | 20.50 | 126.11 | 164,408 | 73,623 | 0.076558 | 0.000 |
| periodic | lzw | 18.91 | 172.23 | 115,496 | 58,729 | 0.038777 | 0.000 |
| periodic | bwt-rle | 9.38 | 110.36 | 557,152 | 197,263 | 0.016456 | 0.000 |
| periodic | range1 | 44.33 | 23.78 | 49,248 | 39,993 | 0.138265 | 0.000 |
| periodic | range2 | 34.33 | 24.58 | 53,892 | 49,905 | 0.065267 | 0.000 |
| periodic | ppm-c | 33.17 | 31.26 | 56,792 | 56,060 | 0.023976 | 0.000 |
| periodic | ppm-d | 38.04 | 31.06 | 56,792 | 56,054 | 0.023793 | 0.000 |
| periodic | ppm | 45.01 | 37.33 | 51,608 | 50,875 | 0.023940 | 0.000 |
| periodic | fse | 117.46 | 137.41 | 65,632 | 57,658 | 0.256093 | 0.000 |
| skewed | huffman | 49.41 | 80.11 | 49,248 | 42,489 | 0.194890 | 0.000 |
| skewed | adaptive-huffman | 36.23 | 48.87 | 65,665 | 39,382 | 0.196324 | 0.000 |
| skewed | rans | 85.63 | 128.18 | 49,248 | 42,662 | 0.131252 | 0.000 |
| skewed | rans4 | 109.41 | 176.44 | 49,248 | 42,673 | 0.131578 | 0.000 |
| skewed | tans | 78.94 | 136.43 | 51,720 | 45,608 | 0.158831 | 0.000 |
| skewed | arithmetic | 86.90 | 27.06 | 49,248 | 38,583 | 0.131289 | 0.000 |
| skewed | adaptive-range | 31.11 | 19.67 | 49,248 | 38,641 | 0.109466 | 0.000 |
| skewed | binary | 11.88 | 12.43 | 49,248 | 41,745 | 0.200809 | 0.000 |
| skewed | context-binary | 9.70 | 9.64 | 49,248 | 39,309 | 0.128518 | 0.000 |
| skewed | rle | 195.53 | 248.90 | 65,888 | 40,554 | 0.227025 | 0.000 |
| skewed | lz77 | 23.42 | 185.66 | 388,128 | 40,457 | 0.224492 | 0.000 |
| skewed | lzss | 16.19 | 181.24 | 130,864 | 40,229 | 0.220591 | 0.000 |
| skewed | lz78 | 20.74 | 69.12 | 217,688 | 138,891 | 0.192423 | 0.000 |
| skewed | lzw | 12.06 | 101.61 | 228,496 | 62,967 | 0.163699 | 0.000 |
| skewed | bwt-rle | 10.94 | 73.68 | 557,152 | 206,002 | 0.274818 | 0.000 |
| skewed | range1 | 62.56 | 49.98 | 177,248 | 170,077 | 0.151329 | 0.000 |
| skewed | range2 | 51.95 | 42.29 | 905,904 | 904,003 | 0.192286 | 0.000 |
| skewed | ppm-c | 10.21 | 8.66 | 1,724,080 | 1,723,866 | 0.116408 | 0.000 |
| skewed | ppm-d | 10.46 | 9.12 | 1,724,080 | 1,723,794 | 0.114149 | 0.000 |
| skewed | ppm | 17.63 | 11.68 | 1,051,688 | 1,051,316 | 0.113546 | 0.000 |
| skewed | fse | 90.81 | 143.33 | 65,632 | 53,994 | 0.141435 | 0.000 |
| uniform | huffman | 170.30 | 117.06 | 49,248 | 33,160 | 1.000417 | 100.000 |
| uniform | adaptive-huffman | 7.48 | 113.13 | 65,665 | 32,896 | 1.000417 | 100.000 |
| uniform | rans | 88.11 | 130.07 | 82,016 | 34,952 | 1.000417 | 100.000 |
| uniform | rans4 | 113.91 | 123.72 | 82,016 | 34,952 | 1.000417 | 100.000 |
| uniform | tans | 71.64 | 130.96 | 137,338 | 34,952 | 1.000417 | 100.000 |
| uniform | arithmetic | 80.05 | 124.47 | 82,016 | 34,968 | 1.000417 | 100.000 |
| uniform | adaptive-range | 27.17 | 119.30 | 131,168 | 34,968 | 1.000417 | 100.000 |
| uniform | binary | 5.05 | 118.24 | 131,168 | 34,968 | 1.000417 | 100.000 |
| uniform | context-binary | 4.34 | 102.73 | 131,168 | 34,968 | 1.000417 | 100.000 |
| uniform | rle | 231.49 | 115.01 | 65,888 | 32,896 | 1.000417 | 100.000 |
| uniform | lz77 | 3.71 | 104.63 | 1,903,440 | 32,896 | 1.000417 | 100.000 |
| uniform | lzss | 3.95 | 121.30 | 299,104 | 32,896 | 1.000417 | 100.000 |
| uniform | lz78 | 7.06 | 125.27 | 759,168 | 32,896 | 1.000417 | 100.000 |
| uniform | lzw | 10.58 | 144.25 | 235,616 | 32,896 | 1.000417 | 100.000 |
| uniform | bwt-rle | 22.14 | 136.19 | 557,152 | 32,896 | 1.000417 | 100.000 |
| uniform | range1 | 15.64 | 114.42 | 263,264 | 32,896 | 1.000417 | 100.000 |
| uniform | range2 | 4.18 | 179.84 | 14,012,632 | 32,896 | 1.000417 | 100.000 |
| uniform | ppm-c | 0.20 | 128.45 | 24,071,984 | 32,896 | 1.000417 | 100.000 |
| uniform | ppm-d | 0.20 | 114.25 | 24,071,984 | 32,896 | 1.000417 | 100.000 |
| uniform | ppm | 0.40 | 123.58 | 14,634,800 | 32,896 | 1.000417 | 100.000 |
| uniform | fse | 68.48 | 125.09 | 131,168 | 32,896 | 1.000417 | 100.000 |
| text | huffman | 22.98 | 14.01 | 55,379 | 56,467 | 0.620726 | 0.000 |
| text | adaptive-huffman | 6.99 | 11.47 | 65,665 | 53,176 | 0.616490 | 0.000 |
| text | rans | 42.27 | 44.65 | 82,016 | 59,106 | 0.617265 | 0.000 |
| text | rans4 | 57.72 | 60.84 | 82,016 | 59,117 | 0.617591 | 0.000 |
| text | tans | 42.77 | 50.45 | 91,936 | 61,248 | 0.620303 | 0.000 |
| text | arithmetic | 49.04 | 15.23 | 82,016 | 55,027 | 0.617300 | 0.000 |
| text | adaptive-range | 17.06 | 10.01 | 82,016 | 55,238 | 0.616141 | 0.000 |
| text | binary | 2.62 | 3.60 | 82,016 | 67,577 | 0.995562 | 0.000 |
| text | context-binary | 2.69 | 3.77 | 82,016 | 57,768 | 0.693382 | 0.000 |
| text | rle | 135.18 | 105.13 | 65,888 | 32,896 | 1.000417 | 100.000 |
| text | lz77 | 9.51 | 91.33 | 458,832 | 38,781 | 0.179034 | 0.000 |
| text | lzss | 3.76 | 70.15 | 194,896 | 50,896 | 0.546481 | 0.000 |
| text | lz78 | 5.28 | 11.35 | 445,568 | 418,044 | 0.716491 | 0.000 |
| text | lzw | 5.45 | 26.04 | 235,616 | 73,801 | 0.494634 | 0.000 |
| text | bwt-rle | 4.06 | 32.62 | 557,152 | 214,769 | 0.550406 | 0.000 |
| text | range1 | 18.64 | 10.25 | 124,328 | 93,855 | 0.567620 | 0.000 |
| text | range2 | 13.63 | 8.67 | 716,416 | 688,550 | 0.647260 | 0.000 |
| text | ppm-c | 2.80 | 2.80 | 2,264,568 | 2,260,036 | 0.235289 | 0.000 |
| text | ppm-d | 2.69 | 2.70 | 2,264,568 | 2,259,909 | 0.231119 | 0.000 |
| text | ppm | 3.93 | 3.89 | 753,336 | 740,028 | 0.341882 | 0.000 |
| text | fse | 55.46 | 50.90 | 65,632 | 69,538 | 0.615848 | 0.000 |

### Raw RFC 1951 stream

| Input | Operation | Encode MiB/s | Decode MiB/s | Encode peak B | Decode peak B | Ratio |
| --- | --- | ---: | ---: | ---: | ---: | ---: |
| constant | deflate | 61.06 | 398.66 | 1,114,160 | 0 | 0.001385 |
| periodic | deflate | 46.68 | 556.75 | 1,114,544 | 0 | 0.002463 |
| skewed | deflate | 11.14 | 135.27 | 1,172,144 | 0 | 0.158439 |
| uniform | deflate | 0.83 | 68.65 | 2,686,160 | 0 | 1.000153 |
| text | deflate | 4.20 | 252.28 | 1,241,072 | 0 | 0.010388 |

### External streams

| Input | Operation | Encode MiB/s | Decode MiB/s | Encode peak B | Decode peak B | Ratio | RAW % |
| --- | --- | ---: | ---: | ---: | ---: | ---: | ---: |
| constant | zlib | 53.49 | 167.29 | 1,114,160 | 0 | 0.001390 | — |
| constant | gzip | 53.71 | 172.27 | 1,114,160 | 0 | 0.001402 | — |
| constant | lz4 | 783.07 | 436.33 | 655,619 | 65,803 | 0.004149 | 0.000 |
| constant | snappy | 304.08 | 199.26 | 202,101 | 34,309 | 0.047281 | 0.000 |
| constant | bzip2 | 198.71 | 306.74 | 1,229,040 | 1,005,394 | 0.000045 | — |
| periodic | zlib | 41.57 | 196.47 | 1,114,544 | 0 | 0.002469 | — |
| periodic | gzip | 42.89 | 227.75 | 1,114,544 | 0 | 0.002481 | — |
| periodic | lz4 | 710.18 | 1447.86 | 655,619 | 65,818 | 0.004330 | 0.000 |
| periodic | snappy | 277.33 | 348.98 | 202,101 | 34,322 | 0.047600 | 0.000 |
| periodic | bzip2 | 6.12 | 67.27 | 15,300,000 | 5,402,571 | 0.000119 | — |
| skewed | zlib | 11.01 | 96.53 | 1,172,144 | 0 | 0.158444 | — |
| skewed | gzip | 10.47 | 99.30 | 1,172,144 | 0 | 0.158456 | — |
| skewed | lz4 | 277.69 | 235.30 | 655,619 | 84,490 | 0.284083 | 0.000 |
| skewed | snappy | 161.32 | 158.30 | 202,101 | 41,628 | 0.262127 | 0.000 |
| skewed | bzip2 | 30.50 | 63.63 | 6,315,024 | 2,597,699 | 0.125113 | — |
| uniform | zlib | 0.82 | 54.65 | 2,686,160 | 0 | 1.000158 | — |
| uniform | gzip | 0.82 | 59.42 | 2,686,160 | 0 | 1.000170 | — |
| uniform | lz4 | 78.83 | 304.68 | 655,619 | 65,536 | 1.000075 | 100.000 |
| uniform | snappy | 62.29 | 124.76 | 202,101 | 32,768 | 1.000254 | 100.000 |
| uniform | bzip2 | 6.32 | 7.31 | 15,300,000 | 5,420,568 | 1.003191 | — |
| text | zlib | 4.09 | 122.67 | 1,241,072 | 0 | 0.010394 | — |
| text | gzip | 3.68 | 111.34 | 1,241,072 | 0 | 0.010406 | — |
| text | lz4 | 289.19 | 518.80 | 655,619 | 71,203 | 0.086313 | 0.000 |
| text | snappy | 123.30 | 154.02 | 202,101 | 39,276 | 0.197614 | 0.000 |
| text | bzip2 | 2.24 | 23.93 | 15,300,000 | 5,403,244 | 0.015683 | — |

### Independent raw blocks

| Input | Operation | Encode MiB/s | Decode MiB/s | Encode peak B | Decode peak B | Ratio |
| --- | --- | ---: | ---: | ---: | ---: | ---: |
| constant | lzf | 101.63 | 351.54 | 99,376 | 32,768 | 0.011505 |
| constant | lz4 | 1910.97 | 492.13 | 295,042 | 32,768 | 0.004242 |
| constant | snappy | 2448.71 | 445.75 | 169,333 | 32,768 | 0.047028 |
| periodic | lzf | 101.94 | 723.19 | 99,760 | 32,768 | 0.011787 |
| periodic | lz4 | 2244.01 | 1913.92 | 295,042 | 32,768 | 0.004600 |
| periodic | snappy | 2581.05 | 2837.16 | 169,333 | 32,768 | 0.047346 |
| skewed | lzf | 17.03 | 336.72 | 137,680 | 32,768 | 0.221443 |
| skewed | lz4 | 359.04 | 305.37 | 295,042 | 32,768 | 0.289194 |
| skewed | snappy | 301.08 | 327.95 | 169,333 | 32,768 | 0.261873 |
| uniform | lzf | 2.04 | 215.75 | 492,544 | 32,768 | 1.030979 |
| uniform | lz4 | 89.93 | 3893.22 | 295,042 | 32,768 | 1.003967 |
| uniform | snappy | 94.93 | 4452.74 | 169,333 | 32,768 | 1.000186 |
| text | lzf | 6.26 | 253.58 | 226,288 | 32,768 | 0.147867 |
| text | lz4 | 320.54 | 484.16 | 295,042 | 32,768 | 0.168862 |
| text | snappy | 395.49 | 786.72 | 169,333 | 32,768 | 0.197360 |

### Byte transforms

| Input | Operation | Encode MiB/s | Decode MiB/s | Encode peak B | Decode peak B |
| --- | --- | ---: | ---: | ---: | ---: |
| constant | bwt | 38.64 | 157.77 | 524,288 | 163,840 |
| constant | mtf | 90.62 | 475.64 | 32,768 | 32,768 |
| periodic | bwt | 9.26 | 177.88 | 524,288 | 163,840 |
| periodic | mtf | 96.95 | 214.44 | 32,768 | 32,768 |
| skewed | bwt | 14.08 | 120.25 | 524,288 | 163,840 |
| skewed | mtf | 79.84 | 404.08 | 32,768 | 32,768 |
| uniform | bwt | 28.24 | 75.43 | 524,288 | 163,840 |
| uniform | mtf | 28.08 | 53.86 | 32,768 | 32,768 |
| text | bwt | 5.08 | 96.49 | 524,288 | 163,840 |
| text | mtf | 35.57 | 75.81 | 32,768 | 32,768 |

### Unsigned words

| Input | Operation | Encode MiB/s | Decode MiB/s | Encode peak B | Decode peak B | Ratio | Encode M/s | Decode M/s | Bits/value |
| --- | --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| constant | uleb128 | 553.80 | 164.80 | 0 | 0 | 0.125000 | 72.588 | 21.600 | 8.0000 |
| constant | fibonacci | 143.29 | 620.60 | 0 | 0 | 0.031250 | 18.781 | 81.343 | 2.0000 |
| constant | omega | 631.10 | 988.81 | 0 | 0 | 0.015625 | 82.719 | 129.606 | 1.0000 |
| constant | exp-golomb | 262.31 | 371.83 | 0 | 0 | 0.046875 | 34.381 | 48.737 | 3.0000 |
| constant | pack | 1856.61 | 1536.91 | 4,096 | 262,144 | 0.015625 | 243.350 | 201.446 | 1.0000 |
| constant | for | 3025.24 | 4632.03 | 264,448 | 262,144 | 0.008789 | 396.525 | 607.130 | 0.5625 |
| constant | simple8b | 4910.72 | 6227.43 | 262,144 | 262,144 | 0.004211 | 643.658 | 816.242 | 0.2695 |
| monotone | uleb128 | 273.31 | 91.96 | 0 | 0 | 0.312019 | 35.823 | 12.053 | 19.9692 |
| monotone | fibonacci | 20.09 | 37.96 | 0 | 0 | 0.323612 | 2.633 | 4.976 | 20.7112 |
| monotone | omega | 119.88 | 73.48 | 0 | 0 | 0.327988 | 15.713 | 9.631 | 20.9912 |
| monotone | exp-golomb | 140.01 | 57.18 | 0 | 0 | 0.421906 | 18.351 | 7.494 | 27.0020 |
| monotone | pack | 1520.31 | 1207.01 | 65,536 | 262,144 | 0.250000 | 199.270 | 158.205 | 16.0000 |
| monotone | for | 1172.00 | 820.59 | 264,448 | 262,144 | 0.118164 | 153.617 | 107.557 | 7.5625 |
| monotone | simple8b | 590.80 | 3825.49 | 262,144 | 262,144 | 0.242432 | 77.437 | 501.415 | 15.5156 |
| clustered | uleb128 | 171.63 | 72.20 | 0 | 0 | 0.372559 | 22.496 | 9.464 | 23.8438 |
| clustered | fibonacci | 18.79 | 31.55 | 0 | 0 | 0.435272 | 2.463 | 4.135 | 27.8574 |
| clustered | omega | 123.67 | 53.45 | 0 | 0 | 0.464127 | 16.210 | 7.006 | 29.7041 |
| clustered | exp-golomb | 129.96 | 35.68 | 0 | 0 | 0.577240 | 17.034 | 4.677 | 36.9434 |
| clustered | pack | 757.65 | 526.21 | 81,920 | 262,144 | 0.312500 | 99.307 | 68.972 | 20.0000 |
| clustered | for | 791.73 | 695.36 | 264,448 | 262,144 | 0.071289 | 103.774 | 91.143 | 4.5625 |
| clustered | simple8b | 370.36 | 1626.29 | 262,144 | 262,144 | 0.330078 | 48.543 | 213.161 | 21.1250 |
| entropy | uleb128 | 49.60 | 19.29 | 0 | 0 | 1.116962 | 6.501 | 2.529 | 71.4856 |
| entropy | fibonacci | 4.79 | 7.48 | 0 | 0 | 1.335510 | 0.628 | 0.981 | 85.4727 |
| entropy | omega | 49.90 | 19.74 | 0 | 0 | 1.109077 | 6.541 | 2.587 | 70.9810 |
| entropy | exp-golomb | 44.74 | 16.14 | 0 | 0 | 1.827530 | 5.865 | 2.116 | 116.9619 |
| entropy | pack | 231.21 | 278.06 | 245,760 | 262,144 | 0.937500 | 30.305 | 36.446 | 60.0000 |
| entropy | for | 401.49 | 211.75 | 264,448 | 262,144 | 0.946289 | 52.625 | 27.755 | 60.5625 |
| entropy | simple8b | 205.69 | 1031.06 | 262,144 | 262,144 | 1.000000 | 26.961 | 135.142 | 64.0000 |

### Signed words

| Input | Operation | Encode MiB/s | Decode MiB/s | Encode peak B | Decode peak B | Ratio | Encode M/s | Decode M/s | Bits/value |
| --- | --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| constant | sleb128 | 560.07 | 168.21 | 0 | 0 | 0.125000 | 73.409 | 22.047 | 8.0000 |
| constant | zigzag | 482.17 | 243.32 | 0 | 0 | 0.125000 | 63.199 | 31.893 | 8.0000 |
| monotone | sleb128 | 180.47 | 79.74 | 0 | 0 | 0.312012 | 23.655 | 10.452 | 19.9688 |
| monotone | zigzag | 232.51 | 75.42 | 0 | 0 | 0.312012 | 30.476 | 9.885 | 19.9688 |
| clustered | sleb128 | 210.30 | 74.97 | 0 | 0 | 0.373535 | 27.564 | 9.826 | 23.9062 |
| clustered | zigzag | 191.34 | 55.17 | 0 | 0 | 0.373535 | 25.080 | 7.231 | 23.9062 |
| entropy | sleb128 | 67.59 | 27.78 | 0 | 0 | 1.120998 | 8.859 | 3.642 | 71.7439 |
| entropy | zigzag | 66.63 | 12.46 | 0 | 0 | 1.120998 | 8.733 | 1.634 | 71.7439 |

### Numeric transforms

| Input | Operation | Encode MiB/s | Decode MiB/s | Encode peak B | Decode peak B | Encode M/s | Decode M/s |
| --- | --- | ---: | ---: | ---: | ---: | ---: | ---: |
| constant | difference | 7212.50 | 6762.60 | 262,144 | 262,144 | 945.357 | 886.388 |
| constant | second | 5072.33 | 3252.62 | 262,144 | 262,144 | 664.841 | 426.328 |
| constant | xor | 5753.08 | 5214.53 | 262,144 | 262,144 | 754.068 | 683.478 |
| constant | byte-shuffle | 1097.33 | 1756.15 | 262,144 | 262,144 | 143.829 | 230.182 |
| constant | bit-shuffle | 305.02 | 122.36 | 262,144 | 262,144 | 39.980 | 16.038 |
| monotone | difference | 9410.53 | 7033.14 | 262,144 | 262,144 | 1233.457 | 921.847 |
| monotone | second | 5473.09 | 3794.03 | 262,144 | 262,144 | 717.369 | 497.291 |
| monotone | xor | 6476.18 | 5625.44 | 262,144 | 262,144 | 848.846 | 737.337 |
| monotone | byte-shuffle | 1017.14 | 1531.07 | 262,144 | 262,144 | 133.319 | 200.681 |
| monotone | bit-shuffle | 277.56 | 104.21 | 262,144 | 262,144 | 36.381 | 13.659 |
| clustered | difference | 6171.47 | 4553.40 | 262,144 | 262,144 | 808.906 | 596.824 |
| clustered | second | 4025.57 | 3942.35 | 262,144 | 262,144 | 527.640 | 516.731 |
| clustered | xor | 6222.47 | 5360.09 | 262,144 | 262,144 | 815.591 | 702.558 |
| clustered | byte-shuffle | 1086.94 | 1191.32 | 262,144 | 262,144 | 142.468 | 156.149 |
| clustered | bit-shuffle | 223.75 | 104.55 | 262,144 | 262,144 | 29.327 | 13.703 |
| entropy | difference | 10239.18 | 6174.82 | 262,144 | 262,144 | 1342.070 | 809.347 |
| entropy | second | 3269.47 | 3868.23 | 262,144 | 262,144 | 428.536 | 507.017 |
| entropy | xor | 6740.54 | 6356.63 | 262,144 | 262,144 | 883.497 | 833.177 |
| entropy | byte-shuffle | 2327.66 | 1037.38 | 262,144 | 262,144 | 305.091 | 135.971 |
| entropy | bit-shuffle | 267.04 | 104.30 | 262,144 | 262,144 | 35.001 | 13.671 |

### Timestamp and value pairs

| Input | Operation | Encode MiB/s | Decode MiB/s | Encode peak B | Decode peak B | Ratio | Encode M/s | Decode M/s | Bits/sample |
| --- | --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| repeated | gorilla | 291.91 | 263.07 | 622,592 | 524,288 | 0.065865 | 19.130 | 17.240 | 8.4307 |
| changing | gorilla | 165.80 | 100.64 | 622,592 | 524,288 | 0.183096 | 10.866 | 6.596 | 23.4363 |
