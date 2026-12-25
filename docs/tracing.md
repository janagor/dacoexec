# DEFLATE-family observation

Include `<dacoexec/trace.hpp>` and check `dacoexec::trace::revision == 1`.
These records describe a single stream. Their in-memory layout is not a wire format.

- Sequences, members and blocks start at one. Zero member or block denotes a stream
  or wrapper record outside that scope. Block numbers count across gzip members.
  A table is identified by its block and alphabet.
- `bits_` is the half-open interval of logical wire bits from the start of the supplied
  stream, including wrappers. Bit zero is the first byte's least significant bit.
  DEFLATE transmits Huffman codes most significant bit first and extra bits least
  significant bit first. `bytes_` counts logical plaintext from zero across members,
  independently of output drains. Equal endpoints denote an empty range. An unknown
  failure position has `has_offset_ == false`.
- Scope begins mark a point. Scope ends cover the entire range of the parent,
  overlapping its children. The stream ends with an `end` record carrying any failure.
  A successful token describes expansion. A match's source interval can intersect
  its output when later copies use a prefix produced by the match itself.
- Dynamic table widths in symbol order are borrowed only during the callback.
  Copy them before retaining a table. Fixed table identifiers imply RFC 1951 widths.
  Integrity checks describe their covered plaintext, with a separate comparison
  for each check. Whole-stream completion requires validation and final EOF.

## Observed steps

Call `decoder.step(input, final, output, work, observer)` on raw DEFLATE, zlib
or gzip. The lvalue observer accepts a `trace::event const &` and returns
`trace::control` without throwing. It runs synchronously. A different callback
can serve each step. Do not retain references, reenter the decoder or modify
its buffers during the call. Select the ordinary or observed overload at the
first step and keep using that form until reset. Mixing forms is an invalid
argument. Ordinary steps instantiate no observation calls.

Return `control::proceed` to keep observing, `control::suppress` to stop callbacks
after this record while finishing validation, or `control::cancel` to stop after
the current bounded transition. No further callbacks occur after cancellation.
Cancelling on a failed transition or its end record returns `cancelled` and
preserves the diagnostic in `observation().error_`.
Cancelling a successful end event returns `cancelled`, leaving whole-stream
completion false. External cancellation between steps invokes no observer.

`decoder.observation()` reports checked total and omitted event counts, the
first omitted sequence (zero when none), cancellation and the terminal diagnostic.
`decoder.progress()` always reports actual consumption, production, verified prefix
and completion, even when detail was suppressed. Reset clears both snapshots.

## Blocks and fields

A valid block starts with a point event followed by BFINAL and BTYPE. The
block ends at EOB or immediately after the stored extent. Any final padding
follows the block. Alignment and final padding records include their actual
bit values and are absent when no bits were skipped. Stored bytes form one
token regardless of page boundaries. A truncated stored body can describe
the prefix already decoded, without a successful block end.

HLIT, HDIST and HCLEN retain the raw field values before adding 257, 1
and 4 respectively. Ordered widths identify the code-length alphabet symbol.
Width symbols and repeat extras identify the first index in the concatenated
literal/length and distance alphabets. A repeat can cross their boundary.
Table events are points at successful installation. Dynamic spans contain
at most 19, 286 and 32 entries respectively for the code-length, literal/length
and distance alphabets. An unused dynamic distance alphabet contains zeros.

Literal and match tokens follow successful reservation and expansion. Their
symbol and extra-bit spans remain separate, including zero-length extra
fields. A failed operation emits no successful expansion token. The terminal
diagnostic remains available from `observation()` even after suppression.

## Wrappers

Zlib reports CMF's method and window separately, then FLG, the aligned DEFLATE
payload and Adler-32. A passing Adler comparison still needs final EOF before
the verified prefix advances. Each gzip member starts a new history. Its
payload scope excludes the header and trailer and includes final DEFLATE
padding. Gzip metadata, extra data, name and comment records carry byte
counts and bit ranges, including string terminators. No metadata is buffered.
FHCRC compares the header before its checksum field and covers no plaintext.
CRC32 and ISIZE checks cover only their member. A member end confirms both.

## Installed consumer

The [strict consumer](../test/cmake/strict/trace_cases.hpp) probes support per
codec, compares continuing and suppressed steps to ordinary calls under identical
page schedules, and cancels at every record of short streams. It runs in both
exception modes with the [installed package](strict-decoding.md). DRL1 does
not implement this DEFLATE event schema.

## Native checks and observation cost

The [release benchmark](../benchmarks/trace_baseline.cpp) decodes one MiB of
32-byte runs with whole input and output spans. It checks every result and
compares the output and allocation count after each batch. The counting mode
accepts every event. The bounded mode copies the first 128 records and their
widths into caller storage, then suppresses the rest.

```sh
clang++ -std=c++20 -O3 -DNDEBUG -Iinclude benchmarks/trace_baseline.cpp \
  test/support/peak_allocations.cpp -o out/trace-baseline
out/trace-baseline
```

On Linux x86-64 with Clang 22.1.5, the benchmark ran three times pinned
to CPU 5 of an Intel Core i5-12450H without sanitizers. Each run took the
median of five batches of 32 decodes. These are the medians across the
three runs in MiB/s. All modes recorded zero decoder allocation attempts.

| Codec | Disabled | Counting | Bounded | Events per stream |
| --- | ---: | ---: | ---: | ---: |
| Raw DEFLATE | 633.32 | 546.48 | 562.86 | 5319 |
| zlib | 186.16 | 180.43 | 180.71 | 5326 |
| gzip | 214.93 | 206.17 | 207.53 | 5331 |

Counting lowered throughput by 13.7% on raw DEFLATE, 3.1% on zlib and
4.1% on gzip. Suppression still requires tracking omitted records. The
bounded collector lowered throughput by 11.1%, 2.9% and 3.4% respectively.

The [paged decode](strict-decoding.md#matched-release-comparison) and
[native encode](encoding.md#native-release-comparison) benchmarks also ran
three times each, rotating the order of the original, pre-observation and
current binaries. The following rates in MiB/s use ordinary calls with no
observer. The original columns use the D01 decoder and the pre-migration
encoder. The middle columns use the strict decoder and native encoder
before adding observation.

| Codec | Decode original | Before | Current | Encode original | Before | Current |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| Raw DEFLATE | 442.84 | 625.22 | 630.52 | 20.37 | 19.81 | 20.11 |
| zlib | 167.30 | 185.58 | 187.67 | 18.98 | 18.95 | 18.81 |
| gzip | 191.80 | 215.63 | 212.81 | 19.13 | 18.97 | 18.73 |

All changes from the pre-observation binaries stayed within 2%, including
truncated input. Wire sizes and encoder allocation counts stayed the same.

The [schedule audit](../test/support/trace_audit.hpp) checks event coverage,
coordinates, match dependencies, counts and suppression with constant
storage. The [mutation campaign](../test/mutation/run.py) advances the
literal endpoint by one bit and requires the two-block assertion to fail.

## Native encoder decisions

For a new raw DEFLATE, zlib or gzip encoding, call
`encode(source, sink, options, observer, stop)`. The stop token is optional.
The lvalue observer receives a borrowed `trace::choice const &` synchronously
and returns `trace::control` without throwing. Do not reenter the encoder
or modify its inputs or output during a callback. Each run starts a new
sequence of choices. They describe only the current encoding experiment.

A decision precedes the first bit of the selected block. The one-based block
number doubles as its sequence. `source_` covers only that block's plaintext
and excludes any lookahead byte. `bit_offset_` includes the wrapper header.
Each available cost counts the entire candidate in bits, including stored
alignment and any required final padding. Strictly lower cost wins, with ties
resolved in fixed, stored, dynamic order. Inputs shorter than three bytes use
the fixed shortcut, leaving all three skipped costs unavailable.

Returning `suppress` disables remaining choice callbacks. Returning `cancel`
stops before writing the chosen block, preserving previously accepted bytes
and the actual read count in the cancelled statistics. A choice alone gives
no write or validation guarantee. Check the [encoding result](encoding.md)
for short writes, cancellation, completed block count and final framing.

## Native validation

The Linux suites passed with GCC 16.2.0 and Clang 22.1.5, including
installed and subproject consumers. The Clang build also enabled execution.
Both installed exception-disabled consumers replayed all 1844 generated
decoder inputs. The [mutation runner](../test/mutation/run.py) caught
all 16 changes at their designated assertions on both passes, including
the literal endpoint and the gzip choice offset. Apple Clang and MSVC
remain unverified.

The Clang libFuzzer runs used ASan and UBSan, 900 seconds per target, a
five-second timeout per input and a 512 MiB RSS limit. The sandbox blocks
LeakSanitizer's process inspection, so the runs used
[`ASAN_OPTIONS=detect_leaks=0`](codec-matrix-v2.md) after confirming the
failure occurred at process exit during seed replay.

| Target | Seed | Executions | Peak RSS (MiB) |
| --- | ---: | ---: | ---: |
| `inflate_decoder` | 1679915158 | 190929 | 259 |
| `zlib_decoder` | 1673078943 | 412912 | 258 |
| `gzip_decoder` | 1673078664 | 478145 | 259 |
| `deflate_round_trip` | 4086148545 | 13887 | 297 |
| `zlib_round_trip` | 4098608066 | 41785 | 265 |
| `gzip_round_trip` | 4096441352 | 90858 | 293 |
| `cross_codec_round_trip` | 4107925769 | 3861 | 264 |

The [decoder comparison](../fuzz_test/stream_reference.py) used Python
zlib 1.3.2 to check the corpus and generate 1866 additional valid streams.
The [encoder comparison](../fuzz_test/encoder_reference.py) checked
1265 corpus inputs and seven boundary cases per codec at both block sizes.
