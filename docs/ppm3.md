# DPC1 order-three PPM archives

The project profiles `ppm-c` and `ppm-d` share [DPP1](ppm.md) exclusion
and update rules with an additional order-three context. PPM-D here
means a particular escape weighting rule. PPMd streams are outside this
format. DPP1 remains a separate order-two archive.

Use [native encoding](encoding.md) with `ppm3::encode` and
`ppm3::encode_options` from `<dacoexec/ppm3/encoder.hpp>`.
For [verified incremental decoding](strict-decoding.md), include
`<dacoexec/ppm3/decoder.hpp>` and use `ppm3::decoder`. The decoder
chooses the model from each frame tag.

## Intervals

1. Reset all history and counts per frame. For each symbol visit the
   available suffixes of length 3, 2, 1 and 0, longest first. Allocate
   a triple row when that suffix first predicts a byte, in input order.
   After 16384 distinct triples, retain and update the existing rows.
   Skip missing triples without eviction. Shorter rows remain unrestricted.
2. Start each symbol with no exclusions. Skip a row with no eligible
   observed symbols. Otherwise use ascending byte order followed by ESC.
   For an eligible count c, PPM-C assigns c and PPM-D assigns 2c − 1.
   In both profiles ESC gets the number of eligible distinct bytes.
3. On a hit, code the byte and stop. Otherwise code ESC and exclude all
   symbols observed in that row. At order −1 code the byte among all
   unexcluded values in ascending order with unit weights and no ESC.
   Reaching order −1 with no remaining byte is invalid.
4. Increment the byte's count in every available row of orders 0 to 3,
   including skipped and unvisited rows. If the unweighted sum in a row
   exceeds 32768 halve each count rounding up. Append the byte to history.

## Layout and checks

Use the [native envelope](archive-formats.md) with ASCII DPC1 then four
zeros. Each tag precedes three little-endian u32 fields for plaintext
length N, body length P and IEEE CRC32 of the plaintext. Tag 01 selects
`entropy_coder::ppm_c` (default) and 02 selects `entropy_coder::ppm_d`.
Both may occur in one archive. P counts one complete [range stream](range-coding.md),
including five final shifts. Its initial zero byte precedes a big-endian
code. Require exactly N symbols, exact byte consumption and zero terminal
code without bit padding. Writers use RAW (00) for ties or expansion.
Readers accept expanded frames within limits. END (ff and three zero
fields) must be followed by EOF.

The size limits and verified publication
rules match [DCR1](context_range.md#limits-and-publication). Invalid
initial codes, impossible intervals or escapes and nonzero terminal
codes report `invalid_payload` at the start of the coded body. Short
or surplus range data within P reports the first missing or unused byte.
A physical short read reports `truncated_archive`.
CRC failure reports `checksum_mismatch` before the frame reaches the sink.
Earlier verified frames can already have been delivered.

## Decoder workspace

For frame limit B use `decoder::workspace_size(B)` bytes of caller
storage. This adds min(B, 16384) contexts and twice as many tree
slots, plus alignment, to the [DPP1 workspace](ppm.md#decoder-workspace).
Each tree slot holds a key, a 32-bit mask and two 16-bit indices.
Each branch tests one history bit, giving a depth bound of 24 and at
most two passes per insertion. An interval step scans at most five
suffixes of 256 symbols each.

See the [independent reference fixtures](../test/fixtures/models/README.md)
for both profiles and mixed frames.

## Encoder workspace

The writer checks the selected profile before the first callback. It
shares the radix tree and the two suffix policies with the decoder.
Both profiles skip model setup for N ≤ 6 and reuse storage across
larger blocks as in [DCR1](context_range.md#encoder-workspace).
Counts, history and the tree restart on each frame. Reserve the decoder workspace with
B staged input bytes in place of plaintext, plus at most B bytes for a
candidate. A full reference candidate can use at most 10N + 5 bytes
for five intervals of at most two normalization shifts each and the
five-byte flush. Check both profiles against independent interval traces
across rescaling and freezing.
