# DPP1 order-two PPM archives

Prediction by partial matching (PPM) uses short contexts to predict bytes.
DPP1 defines a project-specific PPM variant with a fresh model and
[range stream](range-coding.md) per compressed frame. It requires a DPP1
reader and is incompatible with PPMd and DAC1.

```sh
dacoexec compress --algorithm ppm --block-size 65536 input.bin output.dpp
dacoexec decompress --max-output-size 1048576 output.dpp restored.bin
```

Use [native encoding](encoding.md) with `ppm::encode` and
`ppm::encode_options` from `<dacoexec/ppm/encoder.hpp>`.
For [verified incremental decoding](strict-decoding.md), include
`<dacoexec/ppm/decoder.hpp>` and use `ppm::decoder`. Supply END and
exact EOF to complete the archive.

## Layout and bounds

DPP1 uses the [native envelope](archive-formats.md). The first eight bytes
are `44 50 50 31 00 00 00 00`. Each frame starts with a one-byte tag,
then three little-endian u32 values giving plaintext size N, payload size P
and IEEE CRC32 of the plaintext. Tag `00` holds N RAW bytes. Tag `01`
holds a complete range stream of P bytes, including finalization. There
are no transmitted counts, order markers or end symbols. Tag `ff`
requires three zero fields and immediate EOF.

Writers select compression only for P < N. Readers accept expanded
compressed bodies within limits. The default block is 1 MiB. Both
`block_size_` and `max_frame_size_` must be between 1 byte and 16 MiB.
The latter defaults to 16 MiB and bounds N and P before expansion.
The decoder checks the remaining `max_output_bytes_` budget before
decoding, then verifies each frame before publication. The default total
is UINT64_MAX. Zero allows only empty output.

For sixteen ASCII A bytes, N = 16 and P = 6. The payload is
`00 40 ff ff bf 00`. The [fixture generator](../test/fixtures/ppm/README.md)
also produces a six-A tie that selects RAW and a longer escape trace.

## Interval rules

1. Start a frame with empty history and zero counts. For each new byte,
   clear the exclusion set and visit available suffixes of length 2, 1
   and 0, longest first. The empty suffix is the order-zero row.
2. Within each row omit previously excluded symbols. Skip the row if
   no observed symbols remain. Otherwise allocate their counts in
   ascending byte order, then ESC with weight equal to the number of
   distinct remaining symbols. Encode the symbol if present. Otherwise
   encode ESC, exclude every observed symbol in this row and descend.
3. At order −1 assign unit frequency to each unexcluded byte in ascending
   order. An empty set here is invalid. The first byte always uses this
   distribution with total 256. All intervals use the shared integer
   range engine, with at most four intervals per byte.
4. After obtaining the byte, increment its count in **every** available
   context of order 0 through 2, including skipped rows. When a row's
   count sum exceeds 32768, halve all its counts rounding upward.
   Finally append the byte to history, keeping only the last two bytes.

Decode exactly N symbols, then require the range decoder's `finish()` to
consume the entire payload with terminal code zero. Short initialization,
missing normalization bytes, impossible escapes and trailing range bytes
raise `invalid_payload`.

## Decoder workspace

DPP1 uses DCR1 byte normalization and dense byte/pair storage. An escape
updates the exclusion set and suffix cursor without producing output.
These survive page boundaries and yields. One work unit takes a range
byte or selects one interval, scanning at most four suffixes of 256
symbols each. Invalid initial codes, impossible intervals or escapes
and nonzero terminal codes report `invalid_payload` at the start of
the coded body. Missing or surplus range bytes report the first missing
or unused byte.

For frame limit B use `decoder::workspace_size(B)` bytes. This includes
B bytes of plaintext, a two-byte index for each of 65536 byte pairs,
alignment and min(B, 256) + min(B, 65536) context slots. Each row has
256 u16 counts, two u32 totals and two size_t scan bounds. The root and
pair bitmap have fixed size. See the [independent escape trace](../test/fixtures/ppm/escape.trace).
DPC1 shares these counts, exclusions and suffix rules.

## Encoder workspace

The writer skips the model for N ≤ 6 and reuses storage across larger
blocks as in [DCR1](context_range.md#encoder-workspace). Counts and
history restart on each frame. The writer stops at the RAW tie. Its carry
state consists of one pending byte and a count. Add up to B
bytes of candidate storage to the decoder budget, replacing plaintext
scratch with the staged input. Four intervals per symbol and at most
two normalization shifts per interval bound the complete candidate at
8N + 5. Check every escape against the map trace and compare complete
bodies before applying the tie rule.
