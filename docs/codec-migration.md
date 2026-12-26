# Native codec migration inventory

## Available operations

Fifteen codecs expose the [bounded decoder](strict-decoding.md)
and [native encoder](encoding.md). The decoder header for each is
`<dacoexec/<name>_decoder.hpp>`. Require the codec namespace's
`decoder_revision == 1`. The encoder header is `<dacoexec/<name>.hpp>`.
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
| `deflate` | No checksum in the raw format | None |
| `zlib` | One Adler-32 stream at EOF | None |
| `gzip` | Each member after CRC32 and ISIZE | None |

The twelve native archives share signature and field checks, work accounting,
RAW path, scratch-backed CRC pass and publication state machine. DHF1 also
provides a reusable checked writer for native frame headers, optional
metadata, RAW fallback and END. Its ordered senders supply typed codec
errors, host exception pointers and distinct stop completion. No browser
or exception-disabled encoder qualification is claimed.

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

## Remaining work

Each direction needs a measured workspace bound, differential primitive
tests, checked public cutover and installed probes. Keep direct callers
of the shared tools covered until their final migration. The sequence
below uses the committed [samples](../test/fixtures) and
[decoder corpora](../fuzz_test/corpus), together with workspace sharing
and format dependencies. Seed counts measure present test material. They
do not establish relative workload frequency.

| Order | Family | Evidence and dependency |
| --- | --- | --- |
| 1 | DAC1 arithmetic and DAN1 ANS | 28 and 8 archive or payload seeds, plus 10 binary seeds. Include every tag, mixed profiles, RAW and empty frames, both senders and their installed consumers. |
| 2 | LZF, LZ4 and Snappy | 4 LZF, 12 LZ4 and 6 Snappy block and frame seeds. Split raw block operations from framing. Cover linked history, checksums and skipped chunks. |
| 3 | bzip2 | Five decoder seeds plus live reference comparisons. Budget the post-RLE block separately from expanded output and preserve multi-stream checks. |
| 4 | Integer, packing, numeric, time-series and transforms | Four integer, seven packing and eight time-series decoder seeds plus round trips and independent interoperability cases. Migrate remaining bit, block, shuffle and view primitives with their callers. |

### Exception users after DFE1

A source search at the DFE1 cutover finds direct references in 83 library
headers, 2 CLI sources, 46 test files and 14 fuzz sources. These counts
include declarations and header comments. The benchmark sources have no
direct references. Recheck with the following command and follow the
include paths to account for indirect callers.

```sh
rg -l 'dacoexec::exception|\bthrow exception\(|class exception\b' include src test fuzz_test benchmarks
```

* The throwing native and external codec families above still own their
  payload and framing errors. Public references also remain in `bit.hpp`,
  `lzf.hpp`, `lz4.hpp`, `snappy.hpp`, `packing.hpp` and `timeseries.hpp`.
* Shared users include the byte frequency model, BWT transform wrappers, RLE packet helpers,
  LZ history and matcher, frame parser, verified-frame and stream drivers,
  counters, archive and transform views, integer views, frame reader and
  output sink. The BWT, frequency normalization, range coding, LZ matcher and
  RLE packet helpers also serve migrated callers through checked operations.
  Keep their regression suites active.
* Execution still supports the older arithmetic and ANS sender sources.
  Remove obsolete branches from the ordered sender only after the remaining
  public senders and internal sender tests have migrated.
* The CLI's file and command handlers, fixture clients, malformed-input
  matchers, allocation probes, fuzz rejection policies and user examples
  need a final audit. Keep host exceptions distinct from codec failures.
  Remove the type in `error.hpp` only with the last actual user and retain
  `errc`, category and standard error-code formatting.
