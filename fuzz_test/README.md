# Codec fuzzing

Configure with `cmake --preset unixlike-clang-fuzz`, build that binary directory,
and run `ctest --test-dir out/build/unixlike-clang-fuzz -L fuzz -V` in the Nix
Clang shell. Requires Clang 22 and compiler-rt. Instrumentation remains private
to the private fuzz executables; neither stdexec nor a test framework is needed.

Harnesses cap input at 64 KiB except the cross-codec, Snappy, LZ4, LZF, MTF, BWT, integer, numeric, packing, time series, gzip, zlib and DEFLATE round-trip targets
(4096 bytes) and arithmetic payload round-trip target (4097 bytes including
the selector). CTest supplies matching libFuzzer `-max_len` values. Decoder output is limited to 64 KiB; framing
limits each frame to 64 KiB and total output to 256 KiB. Documented decode and
format errors are expected rejections. Unexpected exceptions, assertion failures,
resource failures and sanitizer diagnostics fail the run. The decoder and parser
harnesses execute only their decoding paths. A separate
`dacoexec_fuzz_round_trip` target checks deterministic archive encoding and exact
DHF1 round trips using 1,024-byte frames. It compares full reads with
fragmented reads that report EOF separately, including frame counts. It does not catch
expected decode errors: a valid encoded input must always decode. The separate
corpus, process and coverage feedback keep encoder work out of malformed-input
exploration.

The existing Catch2 codec tests cover maximal canonical width and larger blocks.
The host-only `fuzz.huffman_round_trip_reference` and
`fuzz.huffman_cross_codec_round_trip_reference` tests compare each emitted
archive in both committed and generated corpora with an
[independent Python writer](../test/interop/dhf1.py). The writer reconstructs
the deterministic tree, exact bit widths, RAW decisions, padding and CRC.

Both DHF1 decoder harnesses use real DHF1 archives and compare a single call
against fragmented input, output and quota schedules, including interruption
and reset. The parser allows four frames of cumulative output. Round-trip seeds
are plaintext. Both decoders require END and reject trailing bytes and bad CRC32.
The host-only `fuzz.huffman_decoder_reference` and
`fuzz.frame_parser_reference` tests compare acceptance and exact delivered
output with the independent [Python decoder](huffman_reference.py).
This includes the already verified prefix of damaged multi-frame archives.

The committed bootstrap corpus includes the independent DHF1 golden fixtures,
RAW alphabet, repeated and alternating symbols, skewed data, maximum-width
canonical code, complete 255/256-symbol tables, singleton with partial final byte, truncated data, oversubscribed
and unsupported widths, and an enormous declared size. These fixtures are
independently authored, not claimed as encoder-generated output. To regenerate
additional valid seeds using the actual encoder:

```sh
cmake --build out/build/unixlike-clang-fuzz --target dacoexec_generate_corpus
out/build/unixlike-clang-fuzz/fuzz_test/dacoexec_generate_corpus fuzz_test/corpus
```

This adds fixed-seed repeated, alternating, uniform, skewed, text-like and full
alphabet cases for the codec harnesses. Generated frame archives use 256- and
1,024-byte blocks, producing multiple DATA frames and a partial final block from
4,097-byte inputs. The committed `multi-frame-mixed` seed composes existing
canonical and RAW golden DATA frames with a single END; its truncated companion
exercises a later failure. These composed seeds are independent fixtures, not
claimed as output from the unexecuted corpus utility. Review and commit newly
generated seeds after running the encoder utility.
CTest writes discoveries to the build tree and keeps source seeds unchanged.
CI runs 30 seconds per target on PRs and 300 seconds on scheduled/manual runs;
logs retain libFuzzer execution/coverage statistics and discovered corpus files.
These budgets provide evidence, not a proof of bug absence.

For a failure, preserve the original artifact, replay it directly, and minimize:

```sh
out/build/unixlike-clang-fuzz/fuzz_test/dacoexec_fuzz_frame_parser crash-input
out/build/unixlike-clang-fuzz/fuzz_test/dacoexec_fuzz_frame_parser \
  -minimize_crash=1 -exact_artifact_path=minimized crash-input
```

Replay the minimized case before and after the fix, commit it under the relevant
corpus, and add a focused Catch2 regression for meaningful semantic defects.
Merge corpora with libFuzzer `-merge=1 destination sources...`; do not commit
unreviewed generated corpora. All fuzz binaries accept individual files for replay.

`rle_decoder` accepts complete DRL1 archives and caps input, each frame and
total output at 64 KiB. `fuzz.rle_corpus` replays the
[standalone fixtures](../test/fixtures/rle/README.md) and mutations covering
a missing repeat byte, short literal, extra packet, overlong run, bad CRC and
truncated END. The ordinary and exception-disabled consumers replay the
same seeds. The harness compares complete and fragmented decoding with
an input-derived seed and a finite step bound. It varies input and output
page sizes, finality, quotas and output limits, and resets after interruption.
The comparison covers exact errors, progress, integrity and the delivered
prefix. The separate `cross_codec_round_trip` harness also tests RLE
packets directly so that RAW fallback cannot hide packet failures.

`adaptive_huffman_decoder` checks DAH1 with 64 KiB input, frame and total limits.
The entropy group replays [the DAH1 seeds](../test/fixtures/adaptive_huffman/README.md)
before mutation. The separate `cross_codec_round_trip` harness checks RAW
and compressed DAH1 archives with up to 4096 plaintext bytes.

`lzss_decoder` tests DSS1 with 64 KiB input, frame and total limits.
The cross-codec round trip checks both DSS1 archives and token bodies.
`lzf_decoder` reads a little-endian u16 expected size before its raw block,
with 64 KiB caps. `lzf_round_trip` encodes up to 4096 plaintext bytes.
Regenerate the [DSS1](../test/fixtures/lzss/README.md) and
[LZF](../test/fixtures/lzf/README.md) seeds with their fixture scripts.

The Snappy CI group runs `snappy_decoder` and `snappy_frame_decoder` on
raw blocks and framed streams, each with a 64 KiB input and output cap.
The corresponding `snappy_round_trip` and `snappy_frame_round_trip`
campaigns use up to 4096 plaintext bytes. The latter also concatenates
streams. Regenerate [their seeds](../test/fixtures/snappy/README.md) with
the offline fixtures.

`lz4_decoder` decodes one independent block, then uses the first half of
the input as a dictionary for the remaining block. Input and output are
capped at 64 KiB. `lz4_round_trip` takes up to 4096 plaintext bytes.
The separate `lz4_frame_decoder` caps wire and plaintext at 64 KiB each
and permits up to the format maximum of 4 MiB staged for one block.
`lz4_frame_round_trip` encodes up to 4096 bytes in one or two data frames.
Regenerate the [LZ4 seeds](../test/fixtures/lz4/README.md) with the fixture.

`lz77_decoder` bounds D771 input, frame size and total output at 64 KiB.
`fuzz.lz77_corpus` replays the [independent archives](../test/fixtures/lz77/README.md)
and mutations for malformed distances, truncated and overlong matches,
extra bytes, nonzero flags, cross-frame references and incomplete END.
The round-trip harness checks token groups directly as well as archives.

`lz78_decoder` bounds D781 input, frame size and total output at 64 KiB.
`fuzz.lz78_corpus` replays the [independent archives](../test/fixtures/lz78/README.md)
and mutations for unknown parents, duplicate phrases, short and invalid
final indices, output overruns, cross-frame references and incomplete END.
The round-trip harness checks pairs directly, including those hidden by RAW.

`lzw_decoder` bounds DLW1 input, frame size and total output at 64 KiB.
`fuzz.lzw_corpus` replays the [independent archives](../test/fixtures/lzw/README.md)
and mutations for unavailable codes, nonzero padding, extra bytes,
short codes, output overruns, references across frames and truncated END.
The round-trip harness also checks packed codes before RAW fallback.

`bwt_rle_decoder` bounds DBR1 input, frame size and total output at 64 KiB.
`fuzz.bwt_rle_corpus` replays the [independent archives](../test/fixtures/bwt_rle/README.md)
and mutations of the periodic block. Rows 16 and 0 exercise an out-of-range
index and a CRC failure. The final run expands to eight or six ranks to
test excess and short output. The cross-codec harness checks nonempty
payloads before RAW fallback as well as complete archives.

`ppm_decoder` bounds DPP1 input, frame size and total output at 64 KiB.
`fuzz.ppm_corpus` replays [independent archives](../test/fixtures/ppm/README.md)
and four invalid frames for impossible escapes, short initialization,
trailing bytes and an incorrect range endpoint. The cross-codec harness
checks range payloads directly before RAW fallback.

`fse_decoder` bounds DFE1 input, frames and total output at 64 KiB.
`fuzz.fse_corpus` replays [reference archives](../test/fixtures/fse/README.md)
and mutations of counts, runs, logs, states, marker, bit length and N.
The cross-codec harness also checks valid bodies before RAW fallback.

`mtf_round_trip` treats each input as both symbols and ranks. It checks
decode after encode and encode after decode, each on at most 4096 bytes.
Every sequence of byte ranks is valid, so there are no malformed MTF blocks.
`fuzz.mtf_corpus` replays the hand-written example `02 02 01 02`, the ascending
alphabet, 256 zero ranks and 256 last ranks (`ff`) before the campaign.

`bwt_round_trip` checks up to 4096 plain bytes through both transforms.
`fuzz.bwt_corpus` replays `banana`, `bababa`, the ascending alphabet and
256 zero bytes. The separate `bwt_inverse` harness reads a four-byte
little-endian primary row followed by an arbitrary last column. It checks
the returned length for in-range rows and requires `invalid_argument` for
out-of-range rows. `fuzz.bwt_inverse_corpus` replays the hand-written
`nnbaaa` and `bbbaaa` columns at row 3, empty columns with rows 0 and 1,
and `nnbaaa` with row 6. The four-byte prefix belongs only to the harness.

`ans_decoder` exercises bounded DAN1 decompression and rANS and tANS block decoding.
Its corpus includes empty, RAW, and single-symbol compressed archives. Output is
limited to 64 KiB so malformed declarations cannot request unbounded allocations.

`arithmetic_decoder` exercises bounded DAC1 archive decompression, standalone
frame headers, static model deserialization, and arbitrary range payloads with a
fixed valid binary-symbol model. It also directly decodes adaptive payloads:
the first two bytes are a little-endian uint16 symbol count, followed by range
payload bytes. Counts up to 65535 stay within the output limit and allow
mutations to exercise rescaling without constructing an archive. Both per-frame
and total decoded output are
limited to 64 KiB. Archive rejections include reserved variant tags; argument
errors are unexpected and fail the run. Seeds include independent empty, RAW,
and complete static golden archives, truncated archives and range payloads,
standalone headers, and valid and invalid model precision boundaries. The corpus
utility also generates multi-frame DAC1 seeds from each dataset.

The adaptive corpus contains complete tag `02` archives and direct-payload
envelopes for 64 repeated bytes and 40000 bytes that cross the first rescale,
then introduce every previously unseen symbol. These four seeds were calculated
with an independent Python arbitrary-width range implementation and checked
against the corpus utility. The complete 67-byte repeated-symbol archive is also
frozen as a Catch2 golden fixture, including CRC32 and END.

The binary archive corpus includes complete tag `03` archives for 64 zero bytes,
64 one bytes, and the two bytes `69 96` with a uniform model. These seeds were
calculated with an independent Python integer arithmetic implementation; the
zero-byte archive matches the Catch2 golden fixture. Malformed companions contain
an excessive frequency total, a truncated four-byte model, and a valid but
incorrect model with the zero and one frequencies exchanged. They exercise frame
dispatch, model parsing, termination, and verified output before publication.

Run just this target with:

```sh
cmake --build out/build/unixlike-clang-fuzz --target dacoexec_fuzz_arithmetic_decoder
ASAN_OPTIONS=detect_leaks=0 ctest --test-dir out/build/unixlike-clang-fuzz -R '^fuzz[.]arithmetic_(corpus|decoder)$' -V
```

Disable leak detection only in environments where LeakSanitizer cannot run under
process tracing; ASan and UBSan remain active.

`fuzz.arithmetic_corpus` replays every committed DAC1 seed under ASan/UBSan
before `fuzz.arithmetic_decoder` runs its bounded campaign. Both have the `fuzz`
label, so the existing CI job runs them. Direct model decoding accepts only
`invalid_payload` rejections; constructor argument errors are normalized inside
`deserialize_model()` rather than permitted by the harness.

`binary_decoder` directly exercises the binary arithmetic engine, without an
archive adapter or encoder in the fuzzing path. Its six-byte envelope contains
three little-endian uint16 values: decoded bit count, zero-frequency seed, and
one-frequency seed. The zero frequency is `1 + seed % 65535`; the one frequency
is `1 + seed % (65536 - zero_frequency)`. Every envelope therefore supplies a
valid model, including extreme ratios, and bounds decoding to 65535 bits. The
remaining bytes are arbitrary payload; decoded output is discarded. Only
`invalid_payload` is an expected rejection. Seeds use the independent binary
golden payloads, including E3, rare outcomes, truncation, and trailing data.
The existing `fuzz` CTest label includes this target in CI.

```sh
cmake --build out/build/unixlike-clang-fuzz --target dacoexec_fuzz_binary_decoder
ASAN_OPTIONS=detect_leaks=0 ctest --test-dir out/build/unixlike-clang-fuzz -R '^fuzz[.]binary_decoder$' -V
```

`cross_codec_round_trip` checks all four arithmetic selectors, Huffman, rANS,
tANS, RLE, LZ77, LZ78, LZW, BWT-RLE, PPM and FSE on the same bounded input. It requires exact decoding, with 1–8 KiB frames selected from the input.
It caps input at 4 KiB to improve mutation throughput.
The committed zero seed asserts compressed tags except for FSE, which requires
RAW on singleton input. Dedicated FSE seeds exercise compressed dispatch.
Determinism is checked by compatibility tests and benchmark preflights.
Valid encoder output must decode: this harness catches no exceptions. Seeds include the full alphabet,
a mixed distribution, and 4096 zero bytes. The existing fuzz CTest loop and CI
budgets include this harness. The arithmetic decoder also exercises arbitrary
context-binary payloads using the same bounded two-byte count envelope as
adaptive range. Context archive seeds freeze zero and mixed-bit reference cases.

```sh
ASAN_OPTIONS=detect_leaks=0 ctest --test-dir out/build/unixlike-clang-fuzz \
  -R '^fuzz[.](cross_codec_round_trip|arithmetic_corpus|arithmetic_decoder)$' -V
```

`arithmetic_payload_round_trip` bypasses archive framing and RAW selection for
all four arithmetic variants. Its first byte selects the coder modulo four;
the next 1–4096 bytes are the plain input. Each mutation performs one encode
and one decode, with exact restoration required and no expected exceptions.
Alphabet and zero seeds cover every selector. This complements the malformed
payload decoder campaigns (including the existing Huffman and ANS harnesses).
Large adaptive/context rescaling and deterministic encoding remain covered by
the codec tests and frozen fixtures, outside the fuzzing hot path. Committed
round-trip seeds fit their respective input limits. A normal unit test also
checks compressed frame tags for all codecs using fixed zero input.

```sh
ASAN_OPTIONS=detect_leaks=0 ctest --test-dir out/build/unixlike-clang-fuzz \
  -R '^fuzz[.](cross_codec_round_trip|arithmetic_payload_round_trip)$' -V
```

`deflate_primitives_decoder` exercises individual RFC 1951 Huffman trees
and extra fields. The first byte modulo five selects fixed literals, fixed
distances, or a custom literal/length, distance or code-length tree.
Custom trees start with 288, 32 or 19 one-byte widths respectively. The
remaining bytes supply at most 4096 decoded symbols, with a 64 KiB input
cap. Hand-packed seeds cover end-of-block, reserved codes, a singleton,
a complete code-length tree, oversubscription and truncated extra bits.
This envelope is specific to the harness. Only `invalid_payload` and
`truncated_input` are expected rejections.

The `inflate_decoder` harness reads a single raw RFC 1951 stream directly.
It limits both input and decoded output to 64 KiB. Hand-packed seeds exercise
empty stored and fixed blocks, a cross-block overlap, a dynamic literal,
a code-length repeat spanning two alphabets, invalid repeats, a reserved
block type, truncation and trailing bytes. The expansion seed uses Python
`zlib.compressobj(9, wbits=-15)` on 65,537 copies of the byte `A`.

`deflate_round_trip` encodes at most 4096 plaintext bytes with block sizes
257 and 4096. Both passes check the exact decoded bytes with the original
size as the output cap. Seeds cover bytes 0–255, 514 copies of `A`, two
copies of the ascending byte sequence with a zero appended to each for a
cross-block match, and all triples `(i, j, 255)` for i and j in 0–31.
The triples force dynamic coding with no repeated three-byte sequence.

`numeric_round_trip` tests all three word predictors and both shuffles
at all four widths. It keeps whole elements from up to 4096 input bytes
and caps each typed predictor block at 1024 words. Its seeds are the
wraparound example and bytes 0 through 71. `numeric_layout` consumes a
one-byte width and up to 65535 bytes of arbitrary input. Only invalid
widths and partial elements may return `invalid_argument`. Its seeds use
the [nine-element fixture](../test/fixtures/numeric/) with width 2,
a one-byte truncation, width 3, and an empty block with width 0.

## Integer codes

`integer_round_trip` takes up to 512 big-endian words, including a final
short word. Each word selects its own order and offset. A 72-byte scratch
array holds the mixed stream. The seeds exercise extrema and unaligned I/O.
`integer_decoder` uses byte zero modulo 64 as the order and the low three
bits of the last payload byte as the padding count. It attempts one scalar
of each family on the same bounded payload. Seeds cover valid ULEB128,
overlong zero, continuation past ten groups and a truncated prefix.
Both targets replay the committed corpus in the primitives CI group.

## zlib

The streams CI group runs LZ4 frames, raw DEFLATE, gzip and zlib. `zlib_decoder` consumes
one complete RFC 1950 stream with both input and output capped at 64 KiB.
Seeds include the [Python fixture](../test/fixtures/zlib/), its final byte
removed or replaced by `21` hex, its header replaced by `08 1d`, a preset
dictionary header `78 20` with DICTID `00 00 00 01`, and Python zlib's default stream for 4096 copies
of `A`. `zlib_round_trip` encodes at most 4096 bytes with block sizes 257
and 4096 and limits decoding to the original length. Its seed contains
two copies of the ascending byte sequence 0–255.

## gzip

`gzip_decoder` limits wire and decoded data to 64 KiB each. Seeds include
the [Python fixture](../test/fixtures/gzip/), the same member missing its
last byte, a zeroed CRC, the optional header from `test/gzip_tests.cpp`
followed by the fixture payload and trailer, and two fixture copies
separated by an empty member. Python 3.13.13 `gzip.compress` with
`mtime=0` produced the empty member and a dynamic member of 4096 copies of
`A`. The round-trip seed repeats `gzip` 130 times. `gzip_round_trip` encodes
up to 4096 bytes both as one member and as two independently compressed
halves with 257-byte blocks, then checks the concatenated plaintext.

The models group covers DCR1 and DPC1. `context_range_decoder` and
`ppm3_decoder` cap input, frames and total output at 64 KiB. Each frame
has at most 65793 lower-order rows and PPM adds at most 16384 triples.
[Decoder seeds](../test/fixtures/models/README.md) include mixed tags,
unknown tags, short and trailing range bodies. `models_round_trip`
checks all four profiles on at most 4096 bytes with 1024-byte archive
frames and separate payload round trips even when RAW would win.

## Packed integers

The primitives group runs `packing_decoder` and `packing_round_trip`.
The decoder reads a width byte and little-endian 16-bit count, then tries
the same remaining bytes as fixed fields, frame of reference and Simple-8b.
Input and output each have a 64 KiB limit, including at most 8192 decoded
words. The round-trip harness uses the first byte modulo 65 as a width.
It groups the rest into up to 512 unsigned big-endian words, keeping a
short last word. It checks full words with frame of reference, masks
them to the given width for fixed packing, then to 60 bits for Simple-8b.
Both harnesses replay [committed seeds](../test/fixtures/packing/README.md).

The primitives group includes `timeseries_decoder` and `timeseries_round_trip`.
The decoder reads a two-byte little-endian sample count and a raw block,
with 64 KiB limits on input and decoded sample storage. The round-trip
target takes at most 4096 bytes as big-endian interval and value-bit pairs.
It keeps the low 56 interval bits so at most 256 intervals can accumulate
without overflow. Both replay [committed seeds](../test/fixtures/timeseries/).

The ANS decoder exercises DAN1 and private single-state, four-state
and tANS payloads. [rANS4 seeds](../test/fixtures/rans4/README.md)
include a valid two-symbol archive and one with an invalid fourth lane.
The cross-codec round trip forces private rANS4 payloads even when
the complete writer would select RAW. CTest replays both harnesses'
committed corpora before their campaigns.

The bzip2 decoder caps input and output at 64 KiB. Its independent BZh9
workspace bound applies even to short streams. Replay the reference
single, level9 and multi fixtures from [bzip2](../test/fixtures/bzip2/)
and a copy of single with two leading selector ones (OR byte 23 with
0x18). The bad-cycle seed copies the forward BWT regression vector
from `test/bzip2_tests.cpp`. The strict harness compares whole and
fragmented input, quotas, cancellation and reset. The round-trip harness
splits at the midpoint for concatenated level-1 members and checks the
whole input at level 9, up to 4096 bytes. Each member must have the
same wire bytes and final statistics with full or fragmented reads,
including a separate EOF report.
