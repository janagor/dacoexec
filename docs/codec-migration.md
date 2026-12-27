# Native support matrix

## Available operations

The 27 stream codec namespaces expose the [bounded decoder](strict-decoding.md)
and [native encoder](encoding.md). The decoder header for each is
`<dacoexec/<name>/decoder.hpp>`. Require the codec namespace's
`decoder_revision == 1`. Call `encode` from `<dacoexec/<name>/encoder.hpp>`.
Include `<dacoexec/<name>.hpp>` to get both directions.
LZ4 and Snappy also expose `block_decoder_revision == 1` and
`block_decoder` for raw blocks. Write those blocks with `encode_block`.
The narrower decoder headers and common result protocol are covered by
exception-disabled builds. Native allocation and callback errors can still
propagate as host exceptions outside that profile.

| Name | Verified output | Optional execution |
| --- | --- | --- |
| `rle` | Each DRL1 frame | None |
| `huffman` | Each DHF1 frame | Ordered compression and decompression senders |
| `adaptive_huffman` | Each DAH1 frame | None |
| `lz77` | Each D771 frame | None |
| `lzss` | Each DSS1 frame | None |
| `lz78` | Each D781 frame | None |
| `lzw` | Each DLW1 frame | None |
| `bwt_rle` | Each DBR1 frame | None |
| `context_range` | Each DCR1 frame, order one or two | None |
| `ppm` | Each DPP1 frame | None |
| `ppm3` | Each DPC1 frame, method C or D | None |
| `fse` | Each DFE1 frame | None |
| `arithmetic` | Each DAC1 frame, static or adaptive range, fixed or context binary | Ordered compression and decompression senders |
| `ans` | Each DAN1 frame, rANS, four-lane rANS or tANS | Ordered compression and decompression senders |
| `deflate` | No checksum in the raw format | None |
| `zlib` | One Adler-32 stream at EOF | None |
| `gzip` | Each member after CRC32 and ISIZE | None |
| [`bzip2`](bzip2.md) | Each block after CRC32. Member CRC checked at the trailer | None |
| [`lzf`](lzf.md) | No checksum in the raw format | None |
| [`zstd`](zstd.md) | Optional frame XXH64, low 32 bits | None |
| [`lzma`](lzma.md) | No checksum in .lzma or raw LZMA1 | None |
| [`lzma2`](xz.md) | Raw LZMA2, no checksum | None |
| [`xz`](xz.md) | Contiguous prefix of blocks with CRC32 or CRC64 | None |
| [`brotli`](brotli.md) | No checksum in RFC 7932 | None |
| [`flac`](flac.md) | CRC-16 per frame and optional whole-stream MD5 at EOF | None |
| [`lz4`](lz4.md) | Optional block or frame XXH32. Raw blocks have no checksum | None |
| [`snappy`](snappy.md) | Each data chunk after CRC32C. Raw blocks have no checksum | None |

The fourteen native archives share signature and field checks, work accounting,
RAW path, scratch-backed CRC pass and publication state machine. The writers
share checked callback handling and frame serialization. Each candidate
accounts for any metadata when choosing between compression and RAW. The
six ordered senders supply typed codec errors, host exception pointers and
distinct stop completion. Use the optional `dacoexec::execution` target
and `<dacoexec/execution.hpp>` with stdexec for these six operations.

### Additional stream profiles

The following profiles expose different capabilities by direction.
Each linked guide describes its limits and unsupported variants.

| Name | Read | Write |
| --- | --- | --- |
| [Zstandard](zstd.md) | Concatenated standard and skippable frames, raw, RLE and compressed blocks without external dictionaries | One frame, 128 KiB window, optional checksum, compressed blocks with raw and RLE fallback |
| [LZMA](lzma.md) | Raw LZMA1 and `.lzma`, configurable literal contexts through `lc + lp = 12`, marker and size checks | Both formats, up to 64 KiB match search, optional marker for known sizes |
| [LZMA2](xz.md) | Raw stored and compressed chunks with dictionary, state and property resets | Raw chunks, one property set, stored fallback when compression would not save space |
| [XZ](xz.md) | Concatenated streams, indexes and stream padding, LZMA2 with optional Delta and ARM or PowerPC filters | One stream with explicit block sizes, same filters, none, CRC32 or CRC64 checks |
| [Brotli](brotli.md) | One standard-window stream with all 121 static dictionary transforms | Compressed or stored meta-blocks, fixed tree per category, no dictionary references |
| [FLAC](flac.md) | Native streams, 1–8 channels and 4–32 bits, fixed or variable blocking, LPC through order 32 and stereo decorrelation | Same PCM range, fixed blocking, independent channels and constant, verbatim or fixed predictors |

### File archives

| Name | Read | Write | Integrity |
| --- | --- | --- | --- |
| [ZIP](zip.md) | Seekable ZIP32 and ZIP64, single disk, Store and Deflate | Nonseekable ZIP32 or explicit ZIP64 with signed descriptors | Entry CRC32 and sizes at completion |
| [TAR](tar.md) | Sequential ustar and pax regular files and directories | Known sizes, nonseekable ustar and optional pax | Header checksum, padding, termination and optional gzip or bzip2 integrity |
| [7z](seven_zip.md) | Seekable single volume, plain or encoded header, solid and non-solid Copy, LZMA or LZMA2, optional Delta and ARM or PowerPC filters | Same methods and filters, non-solid with plain header | Header CRC32 and supplied packed, folder and file CRC32 values for each replayed folder |

### Images

| Name | Read | Write | Integrity |
| --- | --- | --- | --- |
| [GIF](gif.md) | GIF87a and GIF89a with RGBA animation compositing | Indexed GIF89a with global or local palettes, interlace, transparency and disposal | LZW end code, exact rectangle, trailer and EOF. No checksum |
| [TIFF](tiff.md) | Classic and BigTIFF main pages, strips and tiles, chunky and separate planes | Both byte orders, raw, PackBits, LZW and zlib Deflate, optional horizontal predictor | Exact block sizes and Adler-32 for Deflate |
| [QOI](qoi.md) | RGB8 and RGBA8, all six opcodes, explicit output order | RGB8 or RGBA8 in either colorspace | Exact pixels, end marker and EOF. No checksum |
| [PNG](png.md) | Static, all legal color types and depths, tRNS, Adam7 | Same, with selectable filter and IDAT capacity | CRC32 per chunk, zlib Adler-32, exact rows and EOF |

### Strict profile

Use `dacoexec::dacoexec` and C++20 with extensions disabled. The
[consumer](../test/cmake/strict/CMakeLists.txt) compiles 48 public headers
individually with exceptions disabled and exercises these operations.
The [memory test](../test/streaming_memory_tests.cpp) counts allocation
attempts with the decoder, scratch and destination already supplied by
the caller. Header inclusion alone gives no resource guarantee.

| Headers under `dacoexec/` | Tested without exceptions |
| --- | --- |
| `errc.hpp`, `result.hpp`, `decoder.hpp` | Structured errors, checked results, status and progress |
| `pcm.hpp` | [Checked interleaved and planar PCM layouts](flac.md) |
| [`gif/decoder.hpp`](gif.md) | Logical screen, incremental LZW and frame events with caller-owned canvas and restoration storage |
| [`tiff/decoder.hpp`](tiff.md) | Seekable directory traversal, bounded block ranges and selected-page decoding with caller-owned band and block storage |
| [`qoi/decoder.hpp`](qoi.md) | Header inspection and incremental QOI decoding in fixed storage, including RGB and RGBA output |
| `image.hpp`, [`png/decoder.hpp`](png.md) | Checked raster layout, PNG header and incremental decoding with caller-owned row or Adam7 storage |
| [`tar/decoder.hpp`](tar.md) | TAR listing and selected-file decoding, including gzip and bzip2 composition |
| `archive.hpp`, [`zip/decoder.hpp`](zip.md) | ZIP index, range reads and selected-entry decoding, including cancellation and reuse |
| [`seven_zip/decoder.hpp`](seven_zip.md) | 7z index, header expansion, solid and non-solid file selection with bounded caller storage |
| [27 decoder headers](strict-decoding.md#strict-headers-and-capability-checks) | All 27 `decoder` types and both `block_decoder` types, including reset, step, cancellation and reuse |
| `trace.hpp` | [Observed decoding](tracing.md) for DEFLATE, zlib and gzip with a bounded nonthrowing observer |
| `bwt.hpp`, `mtf.hpp` | BWT inverse with caller scratch and MTF in both directions |
| `numeric.hpp` | Second differences and reconstruction on 8-bit words, byte and bit shuffles and inverses |
| `packing.hpp`, `timeseries.hpp` | Fixed-width, frame of reference, Simple-8b and time-series span operations in both directions |
| `bit.hpp`, `integer.hpp` | Span bit I/O, scalar integer readers and counted Gamma sequences over caller storage |

The [utility probes](../test/cmake/strict/utility_cases.hpp) and [input
replays](../test/support/utility_schedules.hpp) identify the tested calls.
Follow the [storage and overlap rules](checked-utilities.md). Other
utility instantiations and host iterators have ordinary native coverage.

### Native hosts

The [native encoding table](encoding.md) covers callback, block and
completion contracts. Encoding can allocate. Only a complete result
certifies success. The [observer](tracing.md) also supports DEFLATE,
zlib and gzip encoder choices in this native profile.

All [block and integer operations](checked-utilities.md) are available
to native callers, including forward BWT sorting, all numeric predictors,
scalar and sequence writers, signed mappings and iterator-backed output.
`views.hpp` offers host byte, block, bit, MTF and ZigZag adaptors.
Include `error.hpp` for [message formatting](#host-error-handling) or
`dacoexec.hpp` for the umbrella. Use the [CLI](../README.md#cli) for
native archives, file archives, images and supported external stream formats. Raw LZF, LZ4
and Snappy blocks require the library API.

No browser or WebAssembly operation is qualified. Native tests make
no claims about browser stacks, heap limits, runtime or integration.

## Native qualification

### File archives, images and additional stream formats

The Linux x86-64 qualification used the locked GCC 16.2.0 and Clang
22.1.5 flake environments in C++20 Debug mode. The suites include
the [independent readers and writers](../test/interop/README.md)
for all twelve families, CLI short writes, allocation counters,
embedded projects, core-only installation, relocated consumers and
exception-disabled header probes. Clang also exercises the existing
46 optional execution tests and both execution consumers. The added
formats expose sequential APIs. The optional senders remain limited
to Huffman, ANS and arithmetic coding.

| Build | Native checks | Configuration, consumers and memory | Total passed |
| --- | ---: | ---: | ---: |
| GCC 16.2.0 | 836 | 6 | 842 |
| Clang 22.1.5 with execution | 883 | 8 | 891 |

The format guides above specify the supported subsets. In particular,
archive extraction selects one entry and does not recreate a directory
tree. PNG handles static images. TIFF handles top-left unsigned raster
data, and FLAC handles native integer PCM. External compression
dictionaries, encrypted archives, split volumes, parallel senders for
the added formats and additional filter graphs remain outside these
profiles. The [fixture notes](../test/interop/README.md) record the
reference versions, sanitizer runs and seed provenance. No performance
measurements contributed to acceptance.

### Earlier result-based migration

The implementation at `adaee38` was tested on Linux x86-64 using
the locked Nix flake, CMake 4.1.2 and Ninja 1.13.2. Both Debug builds
used C++20 with extensions disabled, `-O0 -g0` and warnings as errors.
GCC used the default linker. Clang enabled optional execution and built
the benchmark targets. This qualification includes no performance runs.

| Configuration | Native tests | Standalone installed headers | C++ documentation examples |
| --- | ---: | --- | --- |
| GCC 16.2.0 | 681 passed | 57 public and 195 internal | 17 core examples |
| Clang 22.1.5 | 730 passed, including 46 execution tests | 58 public and 205 internal | 17 core and 2 execution examples |

Both builds passed the CLI, memory, independent interoperability, core-only
installation, relocated consumer and embedded consumer checks. Clang
also passed the installed and embedded execution checks. The final focused
runs passed 107 GCC and 153 Clang tests. Formatting and changed-line
`clang-tidy` checks passed. Cppcheck reported no new diagnostics. Its
scan of the affected test translation units produced the same 43 distinct
findings as at `7530acc` after normalizing line numbers.

The Linux CLI test limits file size during both compression and
decompression. Write and flush errors preserved the existing destination
and left no temporary files.

All C++ blocks in the README and codec guides compiled and ran against
the installed headers. Fragments used local drivers with the documented
inputs, a read or write callback, or an inline scheduler for the paired
senders. The [CLI examples](../README.md#cli) and short-write tests also
ran against each installed executable. MSVC, Apple Clang and other
platforms remain unverified.

Both exception-disabled consumers replayed 5,436 generated inputs across
29 corpus groups. Two complete [mutation passes](../test/mutation/manifest.json)
each detected 74 of 74 changes at the designated assertions. The clean
Clang ASan and UBSan build passed all 110 fuzz tests, including the
independent reference comparisons.

The ten round-trip targets that use the shared host sink adapters
also ran with `dacoexec_FUZZ_SECONDS=900`, a five-second input timeout
and a 512 MiB RSS limit. Python independently decoded the resulting
DEFLATE, zlib and gzip encoder corpora.

| Target | Seed | Executions | Peak RSS (MiB) |
| --- | ---: | ---: | ---: |
| `bzip2_round_trip` | 2277844117 | 344054 | 146 |
| `deflate_round_trip` | 2268337609 | 43530 | 299 |
| `gzip_round_trip` | 2310334046 | 249343 | 299 |
| `lz4_frame_round_trip` | 3135030131 | 842443 | 378 |
| `lz4_round_trip` | 3139286866 | 6732183 | 293 |
| `lzf_round_trip` | 3147752064 | 1299869 | 271 |
| `models_round_trip` | 2269379183 | 120938 | 200 |
| `snappy_frame_round_trip` | 3139043364 | 817717 | 374 |
| `snappy_round_trip` | 3144598276 | 2171954 | 283 |
| `zlib_round_trip` | 2283186797 | 121331 | 311 |

## DAC1 and DAN1 qualification

The [DAC1](dac1.md) and [DAN1](dan1.md) decoders accept every profile on each
frame. The mixed-archive checks alternate models, include RAW and compare
every input split with the full-input result. The strict probes exercise
each tag with exact, zero and one-short limits, cancellation and reset.
The ordered decoders use the same frame checks before publication.

The writer checks include independent wire fixtures, an arbitrary-width
range oracle, a scalar four-lane trace and a bit-by-bit tANS reference
packer. The encoder tests compare checksums of concatenated archives
covering 224 DAC1 and 476 DAN1 pre-migration outputs. Tests cover empty input,
RAW ties, every coder and all supported tANS table logs.

For 8192-byte blocks the streaming allocation probe recorded the following
peak encoder allocations in bytes. Both eight and 128 frames gave the
same peaks for each input pattern. Each decoder used 8192 bytes of caller
scratch and allocated zero bytes during decoding.

| Profile | Repeated input | High-entropy input |
| --- | ---: | ---: |
| rANS, rANS4, tANS, static range | 16375 | 15613 |
| Adaptive range, context binary | 16384 | 16384 |
| Fixed binary | 16380 | 16380 |

On Linux x86-64, GCC 16.2.0 and Clang 22.1.5 passed the native suite,
including CLI interoperability, public headers, embedded and installed
consumers. Clang also passed the optional execution suite. Both compilers
ran the execution fixture with compressed and RAW frames. Apple Clang and
MSVC were unavailable. No throughput measurements were taken.

The 110 checks in the clean Clang fuzz build passed. The campaigns below
used `dacoexec_FUZZ_SECONDS=900`, Clang libFuzzer, ASan and UBSan.
Each exception-disabled consumer replayed 4132 generated archive and
frame-parser inputs across the runs. Two [mutation passes](../test/mutation/manifest.json)
each detected 43 out of 43 changes by their designated assertions.

An earlier broad run with 409 accumulated DEFLATE round-trip inputs
exceeded the 512 MiB RSS limit during corpus initialization. The replay
also hit that limit, with 25 MB of live allocations and 249 MB in the
ASan quarantine. Both reported inputs passed 100 repetitions each.
The accumulated corpus passed in batches of 40 at the original limits
and in a single run with a 64 MiB ASan quarantine. The clean build used
the original settings for all targets.

| Target | Seed | Executions | Peak RSS (MiB) |
| --- | ---: | ---: | ---: |
| `adaptive_huffman_decoder` | 3726285727 | 3492821 | 260 |
| `ans_decoder` | 3648281143 | 517519 | 261 |
| `arithmetic_decoder` | 3653474858 | 51360 | 257 |
| `arithmetic_payload_round_trip` | 3645374175 | 636193 | 258 |
| `binary_decoder` | 3658071079 | 4198137 | 266 |
| `bwt_rle_decoder` | 808362672 | 1517600 | 259 |
| `context_range_decoder` | 1399722444 | 1069883 | 258 |
| `cross_codec_round_trip` | 3649466828 | 6958 | 280 |
| `frame_parser` | 3723415183 | 1530825 | 260 |
| `fse_decoder` | 1406254906 | 220683 | 257 |
| `huffman_decoder` | 3722614006 | 2563335 | 260 |
| `lz77_decoder` | 801267259 | 16474597 | 268 |
| `lz78_decoder` | 804681212 | 10680116 | 266 |
| `lzss_decoder` | 803089028 | 14791255 | 262 |
| `lzw_decoder` | 806083350 | 6107796 | 267 |
| `models_round_trip` | 1403287770 | 95344 | 185 |
| `ppm3_decoder` | 1390836007 | 172794 | 166 |
| `ppm_decoder` | 1389550273 | 132606 | 154 |
| `rle_decoder` | 3723829981 | 3375536 | 263 |
| `round_trip` | 3724382346 | 460352 | 264 |

## DBR1, DCR1, DPP1, DPC1 and DFE1 qualification

On Linux x86-64 the locked Nix shells with GCC 16.2.0 and Clang 22.1.5
passed the native suite, public headers, embedded and relocated consumers,
CLI checks and exception-disabled corpus replay. The Clang build also
covered optional execution. The [FSE replay](fse.md#offline-reference-replay)
used all eight pinned standalone logs and the independent Python reader.
The standalone FSE executable, Apple Clang and MSVC were unavailable.
No throughput measurements were taken for these five codecs.

With 8192-byte blocks the streaming allocation probe recorded identical
peak encoder bytes for eight and 128 frames on both entropy profiles.
The strict decoders allocated zero bytes above their caller storage,
including in the recovery and cancellation probes.

| Selector | Peak encoder bytes | Caller scratch bytes |
| --- | ---: | ---: |
| `bwt-rle` | 147524 | 49152 |
| `range1` | 148483 | 4498435 |
| `range2` | 4506627 | 4498435 |
| `ppm` | 4675591 | 4667399 |
| `ppm-c`, `ppm-d` | 9263121 | 9254929 |
| `fse` | 16384 | 16384 |

The five DCR1, DPP1 and DPC1 profiles made no additional allocations
going from one frame to 128 frames with 1, 6, 7 and 32-byte blocks.
The first two block sizes also stayed within the 256-byte RAW budget
in the allocation probe. Independent interval models reproduced all
385 archive encodings per compiler across seven block sizes.

The replay host acquires one reusable workspace per thread on first use.
On both Linux builds, `readelf -Wl` showed 24 bytes of static TLS in the
test and strict consumer binaries and none in the allocation probe.
Listing tests used about 10 MiB peak RSS. The CLI reserves the entire
frame limit without clearing the workspace. Empty DBR1 and DPC1 decodes
each used less than 6 MiB peak RSS. Nonzero scratch tests covered empty,
RAW, compressed and mixed archives. The CLI also accepted expanded
six-byte payloads with an exact one-byte output limit.

The [frame lifetime test](../test/decoder_tests.cpp) counts constructions
across successive RAW frames and both compressed tags. Clang 22 at
`-O3` previously emitted 24576-byte FSE and 9244-byte context table
clears for a RAW header. With the new inline optional state, the largest
clear in the same RAW construction probe was 16 bytes. The decoder
objects grew by eight bytes on this build. Caller scratch sizes stayed
the same.

The [compressed dictionary check](../test/cmake/check_dictionary_initialization.cmake)
detected the original 524320-byte D781 and 30720-byte DLW1 clears
independently. The largest fixed clear across both optimized step functions
was 32 bytes after the fix. Checking all twelve native frame constructors
also identified redundant clears in compressed DAH1 and DBR1 state. Their
constructors now initialize the model fields directly.

The full fuzz label passed 110 checks. Each campaign below ran with
`dacoexec_FUZZ_SECONDS=900`, Clang libFuzzer, ASan and UBSan. Both
strict consumers replayed all 2994 generated inputs from the twelve
native archive decoders and the frame parser. Two runs of the
[source mutations](../test/mutation/manifest.json)
each detected 39 of 39 changes by their designated assertions. A
repeated-byte example could not distinguish the two DPC1 escape
policies. The strict test now uses a repeated 01011 byte pattern with
distinct range endpoints.

| Harness | Seed | Executions | Peak RSS (MiB) |
| --- | ---: | ---: | ---: |
| `adaptive_huffman_decoder` | 877920068 | 1239364 | 258 |
| `ans_decoder` | 3682299536 | 1624133 | 264 |
| `arithmetic_decoder` | 1598756941 | 96018 | 258 |
| `arithmetic_payload_round_trip` | 1586099808 | 780016 | 259 |
| `bwt_inverse` | 1623035824 | 43347200 | 305 |
| `bwt_rle_decoder` | 879554161 | 875309 | 258 |
| `bwt_round_trip` | 1621415995 | 2465895 | 264 |
| `bzip2_decoder` | 3679990456 | 1753733 | 194 |
| `bzip2_round_trip` | 3681108660 | 414055 | 124 |
| `context_range_decoder` | 3510415908 | 613972 | 258 |
| `cross_codec_round_trip` | 876539874 | 9834 | 264 |
| `frame_parser` | 3493289893 | 1321825 | 257 |
| `fse_decoder` | 3518855548 | 129225 | 213 |
| `huffman_decoder` | 3491897646 | 1691496 | 258 |
| `lz77_decoder` | 3496896515 | 3488830 | 261 |
| `lz78_decoder` | 687249259 | 3316923 | 266 |
| `lzss_decoder` | 3497070668 | 3646806 | 261 |
| `lzw_decoder` | 686573442 | 4858469 | 261 |
| `models_round_trip` | 3517277013 | 45146 | 174 |
| `ppm3_decoder` | 3515279177 | 72050 | 122 |
| `ppm_decoder` | 3510806552 | 92993 | 164 |
| `rle_decoder` | 3494315017 | 2144031 | 258 |
| `round_trip` | 3492532493 | 143897 | 257 |

## LZ block and stream inventory

### LZF decoder inventory

One externally sized block is the publication unit. Its expected plaintext
size N bounds scratch exactly. The decoder can read overlapping matches
from that scratch, removing the 8192-byte ring and result allocation.
The defaults allow N up to 16 MiB and 32 MiB of compressed input.
Missing literals, extensions and low offset bytes fail at EOF. Invalid
distances and lengths identify the control byte, and a short expansion
at a packet boundary identifies EOF. LZF has no integrity field.
Test the liblzf block, all control widths, 8192-byte distance, 264-byte
length and empty input. Migrate the matrix, allocation probe, installed
and subproject clients, liblzf comparison and both fuzz harnesses.
There is no CLI or execution sender for this codec.

### LZF encoder inventory

The encoder emits one externally bounded block, including the empty
representation. Collect at most the configured input limit in pages,
then emit a single complete candidate bounded by N + ceil(N/32).
Check that sum against the vector capacity before allocation. The
matcher needs at most 8192 predecessor positions and prefix nodes.
Only DEFLATE supplies a preceding window and it already checks that
sum. LZF, D771 and DSS1 start each parse with no preceding bytes.
Check exact packet bytes, liblzf compatibility, callback counts and
errors, fragmented reads, limits, cancellation and all decoder clients
listed above that also encode.

### LZ4 decoder inventory

Raw sequences require a caller-supplied output ceiling, 16 MiB by
default. Reserve each literal or match before expanding into the same
scratch used for history. Check continuations, the two offset bytes,
overlap and both tail rules. Publish only at the block boundary.
The framed reader can share that parser with a 65535-byte linked
history ring and one plaintext block up to the configured BD maximum
(4 MiB by default). Stream XXH32 over the consumed wire and withhold
each block until its optional checksum passes. This permits detecting
a malformed sequence before a later wire checksum failure. Content size
and hash failures can follow published blocks. Skip metadata in bounded
slices. Check concatenation, dictionary rejection, stored blocks,
including empty ones, all BD values and short final fields.

Migrate the CLI, matrix, memory and fixture adapters, installed and
subproject clients, both liblz4 comparisons and raw and framed fuzz
harnesses. Preserve fixture coverage for reference blocks and frames.
There is no execution sender for this family.

### LZ4 encoder inventory

Keep exact greedy matches, extension byte order and the terminal zero
token for an empty raw block. The callback driver collects one raw
block through EOF. The framed writer can reuse the existing bounded
source loop with an independent block size B of 64, 256, 1024 or
4096 KiB. Check the BD value before any read or write. The candidate
requires at most B + floor(B/255) + 2 bytes with 65536 hash positions
at most. Select stored data on ties and cover the entire plaintext
with one XXH32. Test all callers in the decoder inventory, including
the CLI's early block-size validation, exact and short callback
budgets, concatenated frames and liblz4 cross-decoding.

### Snappy decoder inventory

Share the LZ raw driver and framed payload boundary. Decode a one- to
five-byte size prefix with redundant groups allowed, all literal length
widths and one-, two- and four-byte offsets. Reject trailing bytes and
overruns of the prefix. Raw workspace is the configured plaintext
bound. A framed chunk needs at most 65536 plaintext bytes, including
history. Consume the wire incrementally, apply the existing compressed
chunk ceiling, check masked CRC32C before publishing and preserve earlier
chunks after a failure. Require the initial identifier, recognize
subsequent identifiers and distinguish skippable and unsupported types.
Retain Go wire fixtures and the live filter, malformed vectors, both
consumers, CLI, memory and matrix calls and all four fuzz harnesses.
There is no Snappy execution sender.

### Snappy encoder inventory

Collect one raw block bounded by the configured limit and uint32.
Emit a minimal one- to five-byte prefix directly.
Check candidate capacity N + floor(N/6) + 32
before reserving. Keep the existing hash search and copy tag choices.
For streams, reuse a source page and candidate for chunks of 1 through
65536 bytes. Emit the identifier even on empty input, store ties and
cover every data chunk with the same masked CRC32C as the reader.
Test raw tag vectors, the framed filter, exact sizes, short writes,
single-pass callbacks, CLI validation and the shared caller inventory.

### LZF, LZ4 and Snappy qualification

The streaming tests on Linux x86-64 measured the following peak
allocations in bytes. Eight and 128 full blocks gave identical peaks
for both repetitive and high-entropy streams. All five decoders used
caller scratch and allocated zero bytes.

| Operation | Block size | Encoder peak |
| --- | ---: | ---: |
| LZF | 8192 | 475200 |
| LZ4 block | 8192 | 81954 |
| Snappy block | 8192 | 50549 |
| LZ4 stream | 65536 | 655619 |
| Snappy stream | 8192 | 50549 |

On a local replay, all 1792 encoder cases matched the pre-migration
wire bytes at `3723192`. These included empty blocks, sizes around the
format boundaries and the round-trip corpora. Cross-decoding in both
directions used liblz4 1.10.0, libsnappy 1.2.2, an independent Python
LZF packet reader and literal writer, and Python Snappy framing and
CRC32C. All jointly accepted decoder cases produced identical plaintext.
liblz4 also accepted a zero offset, two last matches less than twelve
bytes from the end and three streams made exclusively of skippable
frames. The [LZ4 profile](lz4.md) rejects all six. The committed liblzf
and Go Snappy fixtures passed. Their pinned live suites were unavailable
offline.

The full Linux native suites passed with GCC 16.2.0 (632 tests) and
Clang 22.1.5 (681 tests including optional execution). These included
the CLI, installed and embedded consumer checks. The LZF, LZ4 and
Snappy examples ran against an installed prefix. Apple Clang and MSVC
were unavailable. No throughput measurements were taken.

All 110 tests in the clean Clang fuzz build passed. Both compilers'
exception-disabled consumers replayed 1252 decoder inputs each. The two [mutation runs](../test/mutation/manifest.json)
each detected 53 of 53 changes through the designated assertions.
The following Clang libFuzzer campaigns ran with ASan, UBSan and
`dacoexec_FUZZ_SECONDS=900`. The DEFLATE family and cross-codec tests
cover the other users of the shared matcher.

| Target | Seed | Executions | Peak RSS (MiB) |
| --- | ---: | ---: | ---: |
| `cross_codec_round_trip` | 686900892 | 9342 | 275 |
| `deflate_round_trip` | 686220363 | 39929 | 319 |
| `gzip_round_trip` | 687707969 | 250485 | 295 |
| `lz4_decoder` | 4012431310 | 1400520 | 260 |
| `lz4_frame_decoder` | 4008844916 | 5797390 | 259 |
| `lz4_frame_round_trip` | 4010434816 | 1651898 | 379 |
| `lz4_round_trip` | 4016201778 | 4119104 | 289 |
| `lzf_decoder` | 1060362844 | 2117957 | 258 |
| `lzf_round_trip` | 1062800903 | 2919747 | 273 |
| `snappy_decoder` | 544252443 | 6056243 | 261 |
| `snappy_frame_decoder` | 542490824 | 4475472 | 261 |
| `snappy_frame_round_trip` | 543579855 | 961777 | 372 |
| `snappy_round_trip` | 545030127 | 2791408 | 352 |
| `zlib_round_trip` | 688590654 | 117450 | 394 |

## BZh inventory

### Decoder

Support byte-aligned non-randomized members at levels 1 through 9,
including empty members and concatenation. Keep the existing rejection
of trailing data, empty bitmap groups, unused selectors, incomplete
trees and nonzero padding. Test the pinned bzip2 1.0.8 vectors, all
singleton bit fields and truncations, unaligned adjacent blocks, a
short BWT cycle, checksum failures and a level-9 block expanding to
45900000 bytes. Check plaintext against the system bzip2 and Python
readers on their shared profile.

For level ceiling L, let B = 100000L. The decoder can reuse caller
storage of 5B + floor(B/50) + 1 bytes for the BWT column, the forward
permutation and selectors. Decode the first RLE twice, checking the
remaining cumulative budget and CRC before publishing each block.
This avoids allocating the expanded plaintext. Bound table storage,
bit lookahead, alphabet and CRC state independently. Report wire
field starts for malformed fields and the EOF position for missing
bits. A later combined CRC failure preserves earlier blocks.

Migrate the CLI, shared codec matrix, installed and embedded clients,
memory probes, both fuzzers and BZh-specific tests. No execution
sender is involved. Keep the BWT, MTF and DEFLATE package-merge
callers covered. Retire the old stream statistics and sink helpers
when their remaining clients are gone.

### Encoder

Write one member with a level digit from 1 through 9. Bound plaintext
and wire bytes independently with the native callback protocol.
Carry a pending run across source calls. Split blocks only before a
record that would exceed the post-RLE capacity B. The BWT sorter
uses at most four 32-bit arrays over B entries. The transform and
16-bit symbols are live in a separate phase from sorting. Keep the
existing 17B + 64 KiB encoder allocation bound and a fixed wire page.

Preserve deterministic cyclic rotation order, both canonical tables,
zero selectors, unaligned adjacent blocks, block CRCs and combined
member CRC. Compare against pre-migration bytes and two independent
readers. Test short writes, fragmented input, exact limits, cancellation
and empty streams. Encoder and decoder clients now use checked operations.

### BZh qualification

On Linux x86-64, a level-9 block containing 45900000 identical bytes
required 15300000 bytes of live encoder storage. For level 1, eight
and 128 blocks both peaked at 1700000 bytes for repetitive and
high-entropy data. The strict decoder allocated zero bytes in all
cases. The [workspace formula](bzip2.md#work-and-storage) gives 502001
caller bytes for a level-1 ceiling and 4518001 for level 9.

The [reference vectors](../test/fixtures/bzip2) cover aligned members,
unaligned block boundaries, every level and a short rotation cycle.
The CLI checks used the flake's bzip2 1.0.8 and Python `bz2`. For
the host comparison, 198 decoder inputs included the five committed
seeds, all 179 generated cases and 14 reference streams. Both
implementations accepted the same 14 inputs within a 64 KiB plaintext
limit and produced identical bytes. Larger reference cases also passed
with a suitable limit in the native tests.

On 1543 encoder cases, the entire wire output matched the old writer
at `0657d0e`. These covered all nine levels, the level-1 and level-9
block boundaries, long runs and the round-trip corpora. The host
replay also cross-decoded those cases with Python in both directions.

GCC 16.2.0 passed all 650 native tests and Clang 22.1.5 passed all 699,
including optional execution. The installed and embedded consumer checks
passed and the [bzip2 example](bzip2.md#c-and-cli) ran against the
installed prefix. A further 42 tests on each compiler covered the final
writer signature, CLI, interoperability, strict consumers and allocation
bounds. MSVC and Apple Clang were unavailable. No throughput measurements
were taken.

The clean Clang fuzz build passed all 110 tests. The exception-disabled
consumers replayed 1476 generated decoder inputs each, including the
other five users of the shared step driver. Both [mutation passes](../test/mutation/manifest.json)
caught all 58 changes at the designated assertions. The campaigns below
ran with ASan, UBSan and `dacoexec_FUZZ_SECONDS=900`.

| Target | Seed | Executions | Peak RSS (MiB) |
| --- | ---: | ---: | ---: |
| `bzip2_decoder` | 3264568131 | 412152 | 258 |
| `bzip2_round_trip` | 3757358138 | 260241 | 130 |
| `cross_codec_round_trip` | 255630349 | 5918 | 273 |
| `lz4_decoder` | 2531897698 | 1799344 | 259 |
| `lz4_frame_decoder` | 2526992894 | 5196617 | 260 |
| `lzf_decoder` | 2533166766 | 4708879 | 260 |
| `snappy_decoder` | 2531729879 | 17541803 | 263 |
| `snappy_frame_decoder` | 2527069724 | 17118417 | 265 |

## Checked utilities

[Storage bounds and operation contracts](checked-utilities.md) cover
BWT, MTF, numeric transforms, packing, time-series blocks, bit I/O,
integer codes and host views. The standalone utility headers build in
the exception-disabled consumer. Its allocation checks use caller-owned
spans, including 4N scratch bytes for BWT inversion. BWT sorting,
iterators and lazy block views are host operations and can allocate or
propagate host exceptions.

Independent checks include explicit cyclic rotations, scalar MTF,
predictors and bit planes, the sixteen Simple-8b selectors and 88
time-series blocks. Python checked 70,404 mixed integer records.
The [installed clients](../test/fixtures/install_consumer/) and
[embedded example](../test/fixtures/subproject_consumer/main.cpp)
show the checked calls and error handling.

GCC 16.2.0 passed 678 native tests and Clang 22.1.5 passed 727,
including optional execution. After adding sinks that accept only rvalues,
both compilers passed 111 utility cases and a separate set of 41 bit and
time-series cases. The final allocation
checks passed, and eight examples compiled and ran against the relocated
installation. MSVC and Apple Clang were unavailable. Benchmark targets
built without performance runs.

The broader sanitizer suite passed all 110 tests. Both exception-disabled
consumers passed 580 generated corpus replays each, including repeat
runs for integer and time-series inputs. Two complete [mutation
passes](../test/mutation/manifest.json) caught all 74 changes at their
designated assertions. A further two passes over 45 changes, including
all 16 utility cases, passed with the final headers. The Clang 22.1.5
campaigns used ASan, UBSan and `dacoexec_FUZZ_SECONDS=900`. The table
lists the last run per target.
The MTF campaign also checks byte block boundaries. Integer fuzzing
checks the permitted error codes per family. It exercises all seven
counted sequence codecs with truncated input and short destinations,
and checks the positive mapping at both ends of the unsigned range.
Each compiler passed 123 focused tests, including temporary proxies and
mixed member and free range endpoints.

| Target | Seed | Executions | Peak RSS (MiB) |
| --- | ---: | ---: | ---: |
| `bwt_rle_decoder` | 1095907272 | 1458048 | 258 |
| `bwt_round_trip` | 1095876778 | 3249946 | 270 |
| `bwt_inverse` | 1094994452 | 260592001 | 279 |
| `bzip2_round_trip` | 1096867946 | 367478 | 145 |
| `cross_codec_round_trip` | 1336240104 | 9276 | 280 |
| `mtf_round_trip` | 1728837896 | 7519402 | 275 |
| `numeric_layout` | 2332399049 | 205161051 | 284 |
| `numeric_round_trip` | 2330083237 | 6145952 | 271 |
| `packing_decoder` | 1940918029 | 137061501 | 283 |
| `packing_round_trip` | 1942005163 | 12785527 | 258 |
| `timeseries_round_trip` | 1751207165 | 2686008 | 296 |
| `timeseries_decoder` | 1739221181 | 21995680 | 265 |
| `integer_round_trip` | 2330100767 | 2015264 | 258 |
| `integer_decoder` | 1922235026 | 190048629 | 269 |

## Host error handling

All codec and utility failures use returned diagnostics. The CLI formats
them at the boundary with the category and message from
`<dacoexec/error.hpp>`. The same header supports `std::error_code` conversion
from `errc` or `failure`. The latter retains its field and location only in
the original diagnostic.

The CLI stages data in an exclusive temporary file and publishes after
processing, flush and close succeed. A short write fails the operation.
Native hosts still handle file, allocation and callback exceptions. Ordered
senders distinguish a stream reporting a failed write from an exception
raised by a stream or another user callback. See the [completion
contract](execution-lifetimes.md).
