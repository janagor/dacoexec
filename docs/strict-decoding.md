# Incremental decoding

## Reference baseline

The starting point is dacoexec 0.0.2 at
`28354494da5fd530e665fd7bfad86cd2499c1e34`. The reference run used
Linux x86-64, the Clang shell from the locked Nix flake (Clang 22.1.5,
CMake 4.1.2 and Ninja 1.13.2), C++20 with extensions disabled. The
ordinary installed consumer passed after copying the installation to a
different prefix. Reproduce in `nix develop .#clang` with these commands.

```sh
cmake -S . -B out/core -G Ninja -Ddacoexec_BUILD_TESTS=OFF -Ddacoexec_INSTALL=ON
cmake -DSOURCE_DIR="$PWD" -DBUILD_DIR="$PWD/out/core" -DGENERATOR=Ninja \
  -P test/cmake/run_install_consumer.cmake
```

This checks the header-only core with CLI, execution, fuzzing and
benchmarks disabled. Native regressions use the `unixlike-clang-debug`
and `unixlike-gcc-debug` presets with tests, installation and CLI enabled
and the matching `test-` presets. Keep `unixlike-clang-fuzz` separate.
Use cached copies of the dependencies pinned in Dependencies.cmake for
offline builds. None is needed by a core-only consumer.

### Provenance

The tracked history lists Jan Aleksander Górski, Jan Górski and Template
Janitor. Authorship alone does not establish ownership or permissions.
There is no tracked project license at the reference revision. Confirm
terms for the library and fixtures with the owner before redistribution.

The [DRL1 vectors](../test/fixtures/rle/README.md) were hand-packed with
Python. Raw DEFLATE examples are hand-packed in the inflate tests.
The [zlib](../test/fixtures/zlib/README.md) and
[gzip](../test/fixtures/gzip/README.md) vectors were generated with
CPython 3.13.13 (PSF license) and zlib 1.3.2 (zlib license). The linked
records include generation instructions. These tool licenses do not
establish redistribution terms for the repository or its test data.

## Wire contract

The reference vectors use half-open byte ranges relative to each stream.
The exact output limit below admits the complete plaintext. Completion
always requires EOF. The raw payload in both Wikipedia files is identical.

| Fixture | Plaintext | Payload | Exact limit | Integrity and completion |
| --- | --- | --- | ---: | --- |
| rle/repeat.drl | AAAA | [21,23) | 4 | frame CRC at [17,21), END at [23,36) |
| raw 72 04 0c 08 00 | AAAA | [0,5) | 4 | structural only, final EOB ends at bit 40 |
| zlib/wikipedia.z | Wikipedia | [2,13) | 9 | Adler-32 at [13,17), provisional until EOF |
| gzip/wikipedia.gz | Wikipedia | [10,21) | 9 | member CRC and ISIZE at [21,29), more members allowed |

The new diagnostic policy distinguishes checksum mismatch after
provisional output, malformed framing (including unexpected suffixes),
truncated input and a configured output limit. A second invalid gzip
member cannot revoke verification of the first. A DRL1 header that
declares four bytes with a cap of three fails at byte 21 before any body
read, even if the body is missing. No part of a failing frame is delivered.

See [synchronous observation](tracing.md) for the optional DEFLATE-family
event stream, bounded collectors and allocation measurements.

## Throughput baseline

Use the Clang shell without sanitizers. The standalone benchmark prepares
one MiB of 32-byte runs, cycling through values 0–250. It checks full
plaintext on success and requires failure after deleting the last wire
byte. Report the median of five batches of 32 decodes in plaintext MiB/s,
including attempted plaintext for rejected input. Count C++ allocation
attempts only inside the decode loop, excluding the host buffers.

```sh
clang++ -std=c++20 -O3 -DNDEBUG -Iinclude benchmarks/decode_baseline.cpp \
  test/support/peak_allocations.cpp -o out/decode-baseline
out/decode-baseline
```

| Codec | Valid MiB/s | Attempts | Truncated MiB/s | Attempts |
| --- | ---: | ---: | ---: | ---: |
| DRL1 | 324 | 3 | 320 | 8 |
| Raw DEFLATE | 457 | 0 | 470 | 4 |
| zlib | 168 | 0 | 183 | 4 |
| gzip | 125 | 0 | 181 | 4 |

The host was also compiling tests. Rerun both binaries on an idle host
before attributing any difference to implementation changes.

## Failure categories

Include `<dacoexec/errc.hpp>` for numeric codes. Invalid archive, frame
or payload describes malformed input. Truncation distinguishes a missing
required archive field from a missing field in an external stream.
Checksum mismatch reports failed integrity. Invalid argument or state
reports caller misuse. Insufficient workspace is `capacity_exceeded`,
a configured output policy is `output_limit_exceeded` and an
unrepresentable count is `numeric_overflow`. Host reporting remains in
`<dacoexec/error.hpp>`.

### Results

`<dacoexec/result.hpp>` provides `result<T>::success(value)` and
`result<T>::fail(failure)`. Use `has_value()` to distinguish success.
`value_if()` and `error_if()` point into the result and return null for
the inactive alternative. Do not retain them across replacement or
destruction. `result<void>::success()` carries no value and has no
`value_if()`. The `result_value` constraint admits small trivial values
up to 64 bytes with nonthrowing copy, move and destruction. A failure
requires a code and a field. If `has_offset_` is true, `bit_offset_`
denotes the offending field start or the first missing bit measured
from the beginning of the supplied stream. Zero is a valid location.

## Strict headers and capability checks

Include the selected header directly for a dependency-free C++20 decoder.
The shared headers are `<dacoexec/errc.hpp>`, `<dacoexec/result.hpp>` and
`<dacoexec/decoder.hpp>`. All supported decoders expose `reset`, `step`,
`progress` and `cancel`. The table uses namespaces within `dacoexec`.

| Header | Capability | Output verification |
| --- | --- | --- |
| [`<dacoexec/rle_decoder.hpp>`](rle.md) | `rle::decoder_revision == 1` | Each frame before delivery |
| [`<dacoexec/adaptive_huffman_decoder.hpp>`](adaptive_huffman.md) | `adaptive_huffman::decoder_revision == 1` | Each DAH1 frame |
| [`<dacoexec/lz77_decoder.hpp>`](lz77.md) | `lz77::decoder_revision == 1` | Each D771 frame |
| [`<dacoexec/lzss_decoder.hpp>`](lzss.md) | `lzss::decoder_revision == 1` | Each DSS1 frame |
| [`<dacoexec/lz78_decoder.hpp>`](lz78.md) | `lz78::decoder_revision == 1` | Each D781 frame |
| [`<dacoexec/lzw_decoder.hpp>`](lzw.md) | `lzw::decoder_revision == 1` | Each DLW1 frame |
| [`<dacoexec/bwt_rle_decoder.hpp>`](bwt_rle.md) | `bwt_rle::decoder_revision == 1` | Each DBR1 frame |
| [`<dacoexec/context_range_decoder.hpp>`](context_range.md) | `context_range::decoder_revision == 1` | Each DCR1 frame |
| [`<dacoexec/ppm_decoder.hpp>`](ppm.md) | `ppm::decoder_revision == 1` | Each DPP1 frame |
| [`<dacoexec/ppm3_decoder.hpp>`](ppm3.md) | `ppm3::decoder_revision == 1` | Each DPC1 frame |
| [`<dacoexec/ans_decoder.hpp>`](dan1.md) | `ans::decoder_revision == 1` | Each DAN1 frame |
| [`<dacoexec/arithmetic_decoder.hpp>`](dac1.md) | `arithmetic::decoder_revision == 1` | Each DAC1 frame |
| [`<dacoexec/fse_decoder.hpp>`](fse.md) | `fse::decoder_revision == 1` | Each DFE1 frame |
| [`<dacoexec/huffman_decoder.hpp>`](dhf1.md) | `huffman::decoder_revision == 1` | Each frame before delivery |
| [`<dacoexec/deflate_decoder.hpp>`](deflate.md) | `deflate::decoder_revision == 1` | No integrity check |
| [`<dacoexec/zlib_decoder.hpp>`](zlib.md) | `zlib::decoder_revision == 1` | One stream at EOF |
| [`<dacoexec/gzip_decoder.hpp>`](gzip.md) | `gzip::decoder_revision == 1` | Each member after CRC32 and ISIZE |
| [`<dacoexec/bzip2_decoder.hpp>`](bzip2.md) | `bzip2::decoder_revision == 1` | Each block after CRC, before member CRC |
| [`<dacoexec/lzf_decoder.hpp>`](lzf.md) | `lzf::decoder_revision == 1` | Raw block, no checksum |
| [`<dacoexec/zstd_decoder.hpp>`](zstd.md) | `zstd::decoder_revision == 1` | Optional low 32 bits of frame XXH64 |
| [`<dacoexec/lzma_decoder.hpp>`](lzma.md) | `lzma::decoder_revision == 1` | No checksum in .lzma or raw LZMA1 |
| [`<dacoexec/lzma2_decoder.hpp>`](xz.md) | `lzma2::decoder_revision == 1` | No checksum in raw LZMA2 |
| [`<dacoexec/xz_decoder.hpp>`](xz.md) | `xz::decoder_revision == 1` | Contiguous prefix of CRC32 or CRC64 blocks |
| [`<dacoexec/brotli_decoder.hpp>`](brotli.md) | `brotli::decoder_revision == 1` | No checksum in RFC 7932 |
| [`<dacoexec/flac_decoder.hpp>`](flac.md) | `flac::decoder_revision == 1` | Frame CRC-16 before delivery and optional PCM MD5 at EOF |
| [`<dacoexec/lz4_decoder.hpp>`](lz4.md) | `lz4::decoder_revision == 1` | Optional block or content XXH32 |
| [`<dacoexec/lz4_decoder.hpp>`](lz4.md) | `lz4::block_decoder_revision == 1` | Raw block, no checksum |
| [`<dacoexec/snappy_decoder.hpp>`](snappy.md) | `snappy::decoder_revision == 1` | Each chunk after masked CRC32C |
| [`<dacoexec/snappy_decoder.hpp>`](snappy.md) | `snappy::block_decoder_revision == 1` | Raw block, no checksum |

[7z](seven_zip.md#reading) provides `seven_zip::decoder_revision == 1`
in `<dacoexec/seven_zip_decoder.hpp>`. Like [ZIP](zip.md#reading), it
reads a stable `archive::range_source`. Supply index scratch for the
header and reset the decoder on the chosen entry before advancing the
index. Solid folders require replaying even the substreams after that
file. Wait for `done` before publishing any selected bytes.

[TIFF](tiff.md#reading) provides a separate seekable interface in
`<dacoexec/tiff_decoder.hpp>` with `tiff::decoder_revision == 1`.
Index the directory chain and copy the selected page before advancing.
The page reports its scratch size, including a complete band of visible
rows and one potentially padded strip or tile. Only Deflate tags 8 and
32946 carry Adler-32 integrity checks.

Native archive decoders provide `decoder::workspace_size(max_frame_size)`.
An invalid limit returns zero. Reset checks the frame limit independently
of scratch size. DBR1 needs six times the frame limit, including its
last column and unaligned occurrence indices. DFE1 stages a reverse
stream and needs twice the limit. The three context models also reserve
their row and index storage in caller scratch. Use the workspace query
for the exact amount, including any alignment padding.

bzip2, LZF, LZ4, Snappy, Zstandard, LZMA, LZMA2, XZ, Brotli and FLAC take their entire limits structure in
`decoder::workspace_size(limits)`. For raw LZ4 and Snappy use
`block_decoder::workspace_size(block_limits)`. Pass the same options to
`reset`. Raw blocks stay private until valid EOF. An LZ4 stream can
deliver a block before the frame's final content hash. Its contiguous
verified prefix cannot advance over a frame with unchecked plaintext.
Zstandard follows the same prefix rule and uses the window cap to size
the history ring and both block pages. LZMA takes dictionary and
literal context limits for its history ring and probability tables.
Raw LZMA2 uses the configured dictionary size and four context bits.
XZ reserves the dictionary cap and 16 bytes per index record in addition
to the probability tables. Its verified prefix stops at the first nonempty
block without a check.
FLAC reserves one block of signed samples from the channel and block
size caps. The verified prefix covers frame CRCs. Only
`md5_verified()` confirms a supplied STREAMINFO digest at EOF.
Brotli reserves its window and prefix tables from the window and tree caps.
It delivers output incrementally and leaves the verified prefix at zero.

A package reporting version 0.0.2 can predate these declarations. Require
the selected revision and compile real calls with the same options as the
consumer. The [consumer probe](../test/cmake/strict/main.cpp) exercises
each decoder against both installed and embedded targets. The installation
test also stages an outdated revision under the same package version and
requires the matching assertion to fail.

## DRL1 capability revision 1

Use the [DRL1 step loop](rle.md) with caller-owned scratch. The shared
protocol and DRL1 decoder headers are tested in C++20 with exceptions
disabled. The umbrella and encoding headers are outside this profile. Test a clean installation with both consumer variants.

```sh
cmake --install out/core --prefix "$PWD/out/prefix"
cmake -G Ninja -S test/cmake/strict -B out/probe -DCMAKE_PREFIX_PATH="$PWD/out/prefix"
cmake --build out/probe
ctest --test-dir out/probe --output-on-failure --no-tests=error
```

On Linux x86-64 with the baseline Clang shell, `failure` occupies 16 bytes.
Both `result<void>` and `result<step_status>` occupy 24 bytes and are
trivially copyable. The decoder occupies 264 bytes with alignment 8.
These are measurements, not ABI guarantees. Its reset, step, cancellation
and progress operations use fixed fields, spans, bounded copies and a
constant CRC table. They call no C allocator or host I/O. The
`streaming.memory` test also counts C++ allocation attempts across success,
failure and cancellation, and repeats two and twenty frames at the same
8192-byte workspace.

During an initial concurrent build, even the unchanged raw decoder lost
more than half its measured throughput. Repeating the release comparison
with both binaries pinned to CPU 5 gave 274 versus 269 MiB/s on valid
DRL1 and 272 versus 271 MiB/s after truncation. Both differences were
below 5%. The new decode loop made zero allocations for either workload.

## Local source mutations

Run `CXX=clang++ python3 test/mutation/run.py` from the Clang shell. This
host-only tool runs the exception-disabled probe against a clean copy of
the headers and each [single-site mutation](../test/mutation/manifest.json)
in a fresh temporary directory. The manifest names the exit code of the
specific [DRL1](../test/cmake/strict/rle_cases.hpp),
[DHF1](../test/cmake/strict/huffman_cases.hpp) or
[DEFLATE family](../test/cmake/strict/stream_cases.hpp) assertion that must
catch each defect. A crash or unrelated failure never counts as a kill. Both
campaigns must agree and the source and fixture hashes must stay unchanged.
The runner also builds a separate [native encoder probe](encoding.md#local-checks)
with exceptions enabled.

## Native qualification

See the [current native qualification](codec-migration.md#native-qualification)
for all supported operations. The initial four decoder implementations
were measured at `3180eec` on Linux x86-64
(Intel Core i5-12450H). The runs used the locked Nix flake toolchains,
CMake 4.1.2 and Ninja 1.13.2. Native debug suites used C++20 with extensions
disabled and `-O0 -g0`. The GCC and Clang builds exercised the CLI and
header-only core. The Clang build also enabled execution and benchmarks.

| Configuration | Coverage |
| --- | --- |
| GCC 16.2.0 and Clang 22.1.5 | Native decoder tests, CLI interop, independent headers, relocated installation and embedded consumer |
| Both compilers with `-fno-exceptions` | Strict headers, calls for the original four capabilities and decoder seed replay |
| Clang with ASan, UBSan and libFuzzer | Whole and fragmented schedules, damaged streams, cancellation, round trips and primitive checks |
| Other platforms and compilers | No qualification recorded |

The current [strict profile](codec-migration.md#strict-profile) also
covers selected bounded utility operations. It excludes the umbrella,
native codec encoders, views, CLI and execution layer. No browser
support is claimed. Both the installed and the embedded strict probes
link only `dacoexec::dacoexec`.

### Storage

Native archives were measured on Linux x86-64 with Clang 22.1.5,
all with alignment 8. B is the configured maximum frame size. The
context model figures give the total scratch at B = 1 MiB. Keep
D781 outside small stacks. Its dictionary occupies most of the object
and is initialized one entry at a time. Sizes can change across builds.

The native frame driver reserves inline storage for the compressed state.
Only a validated compressed frame header triggers construction. Successive
RAW frames copy and verify their plaintext without initializing a dictionary,
probability model or entropy table. Each subsequent compressed frame
constructs fresh state, including when switching between profile tags.

D781 initializes a root entry and DLW1 starts with implicit literals.
Both populate dictionary slots on demand. On native Clang builds with
the GNU driver, the [dictionary initialization check](../test/cmake/check_dictionary_initialization.cmake)
compiles both public step functions with `-O3 -fno-exceptions`. It rejects
fixed-size bulk memory operations larger than a 4096-byte work slice.

| Decoder | Object bytes | Caller scratch | Output policy |
| --- | ---: | --- | --- |
| DRL1 | 264 | One frame, up to 16 MiB | Cumulative plaintext |
| DAH1 | 6928 | One frame, up to 16 MiB | Cumulative plaintext |
| D771 | 288 | One frame, up to 16 MiB | Cumulative plaintext |
| DSS1 | 288 | One frame, up to 16 MiB | Cumulative plaintext |
| D781 | 524576 | One frame, up to 16 MiB | Cumulative plaintext |
| DLW1 | 24840 | One frame, up to 16 MiB | Cumulative plaintext |
| DBR1 | 1584 | 6B | Cumulative plaintext |
| DCR1 | 9520 | 35128323 bytes at 1 MiB | Cumulative plaintext |
| DPP1 | 9584 | 36444167 bytes at 1 MiB | Cumulative plaintext |
| DPC1 | 9584 | 45619217 bytes at 1 MiB | Cumulative plaintext |
| DAN1 | 19568 | B | Cumulative plaintext |
| DAC1 | 5512 | B | Cumulative plaintext |
| DFE1 | 24880 | 2B | Cumulative plaintext |
| Raw DEFLATE | 38840 | None | Cumulative plaintext |
| zlib | 38872 | None | Cumulative plaintext |
| gzip | 38920 | None | Cumulative across all members |
| DHF1 | 1536 | One frame, up to 16 MiB | Cumulative plaintext |

Set `max_output_bytes_` explicitly when processing untrusted streams.
The default is `UINT64_MAX`. Zero admits empty plaintext. The benchmark
used a 1 MiB output cap and caller-owned pages. The strict parsers retain
fixed arrays or spans and use no C heap functions. Allocation counters
recorded zero C++ allocation attempts for decoding, including the damaged
inputs and cancellation checks. The memory test uses eight and 128 blocks
at the same block size, in addition to the DRL1 frame checks above.

The host stack limit was 16 MiB. Clang's `-fstack-usage` report for
`benchmarks/decode_baseline.cpp` recorded 47640 bytes for the optimized
`main` frame and up to 8456 bytes for a separate driver frame containing
the two 4096-byte I/O pages. With whole spans in
[`benchmarks/trace_baseline.cpp`](../benchmarks/trace_baseline.cpp), the
optimized `main` frame used 39272 bytes. Each number measures one function frame.
They do not bound total call depth. Store decoder objects outside the stack
when stack space is limited.

### Matched release comparison

Both binaries were compiled with Clang 22.1.5, `-std=c++20 -O3 -DNDEBUG`
and no sanitizers. The baseline uses the original decoder APIs at
`28354494`. The current harness uses the same prepared bytes, bounded
sink, five batches and median calculation described above. Both binaries
were pinned to logical CPU 5 and run sequentially after the test builds.

The table reports MiB/s. It takes the median of four warmed runs of
each binary, alternating which binary ran first. Each run reports its
own five-batch median. Cold runs placed DRL1 near 437 MiB/s for whichever
binary ran first and 278–299 MiB/s for the second.

| Codec | Original valid | Strict valid | Original truncated | Strict truncated |
| --- | ---: | ---: | ---: | ---: |
| DRL1 | 302 | 289 | 307 | 283 |
| Raw DEFLATE | 452 | 596 | 430 | 578 |
| zlib | 165 | 175 | 168 | 181 |
| gzip | 191 | 217 | 196 | 222 |

DRL1 lost 4.1% on valid input and 7.7% after truncation. Differences varied
between runs. In the last pair, both losses were below 2%. A separate
check using whole spans in one call measured 291–296 MiB/s after truncation.
The same input using 4 KiB pages gave 284–296 MiB/s. The ranges overlap,
so removing host paging alone did not consistently recover the loss.

To check sensitivity to packet count, repeat the DRL1-only benchmark
with `i / 4U` and `i / 128U` in the input generator. In two runs with
reversed order, four-byte runs lost 6–12% on both workloads while
128-byte runs stayed within 3%. This is consistent with the cost of
resumable packet transitions. The 32-byte case varied too much to
attribute the full slowdown to that cost.

### Validation details

The [interoperability suite](../test/interop/) exercises Python zlib
and gzip in both directions. The scheduled input tests compare complete
and split reads, including every short truncation, bit flips, cancellation,
reset and synthetic absolute offsets beyond 2³² and 2⁵³. The allocation
test supplies the DRL1 frame workspace before measuring the decoder.
This excludes the host vector allocation used by the generic fixture.

With Python available, the host fuzz suite runs
[`fuzz.inflate_reference`, `fuzz.zlib_reference` and `fuzz.gzip_reference`](../fuzz_test/stream_reference.py)
after their decoder campaigns. Each replays the committed and writable
corpora against Python zlib with a 64 KiB input and plaintext cap. These
tests compare acceptance and exact output, require complete framing and
walk every gzip member. They also reuse each input as plaintext for an
independently encoded case. A local replay checked 1356 corpus inputs and
1356 generated streams with both Clang and GCC.

Python zlib can accept length 258 via symbol 284 and permit distances
outside an advertised zlib window. The replay checks the offending extra
bits or widens the header and compares the resulting plaintext. Default
zlib also rejects dynamic tree counts above 30 distance symbols. A strict
success on this reference limitation is counted separately.

The Clang fuzz build used `-O2 -g -DNDEBUG` with private libFuzzer,
AddressSanitizer and UndefinedBehaviorSanitizer instrumentation. It
ran the primitive, raw, zlib and gzip decoder harnesses plus all three
DEFLATE-family round trips for 900 seconds each.

The shared LZ77 history also passed five separate sanitizer campaigns
with `dacoexec_FUZZ_SECONDS=900`, a 5-second timeout per input and a
512 MiB RSS limit. Each target passed its committed corpus replay before
fuzzing. No sanitizer failures, timeouts or crash artifacts occurred.

| Target | Seed | Executions | Peak RSS (MiB) |
| --- | ---: | ---: | ---: |
| `lz77_decoder` | 2964111787 | 5449076 | 281 |
| `lzss_decoder` | 2971424067 | 12124207 | 277 |
| `lzf_decoder` | 2970352268 | 7736012 | 258 |
| `lzf_round_trip` | 2970459085 | 3278869 | 273 |
| `cross_codec_round_trip` | 3117851768 | 9407 | 295 |

During the earlier 30-second suite under concurrent test builds, the
cross-codec target reached CTest's aggregate 60-second timeout while
loading a writable corpus of 198 inputs alongside three committed seeds.
All 201 replayed successfully with a 444 MiB peak. The registered target
then passed in 32 seconds in isolation, keeping its 5-second per-input
timeout and 512 MiB RSS limit. Two independent source mutation campaigns
caught all ten defects at their designated assertions.

One direct retry of the cross-codec executable reported a peak RSS of
2401 MiB at corpus initialization, already above the limit. In a fresh
CMake child the flagged input passed 100 times at a peak of 400 MiB.
The full replay above started at 36 MiB in another fresh process.
The limits stayed unchanged.
