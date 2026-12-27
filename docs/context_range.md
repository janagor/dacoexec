# DCR1 higher-order range archives

Use `range1` for one byte of history and `range2` for two bytes.
Both use the [integer range engine](range-coding.md). Existing
[DAC1](dac1.md) archives keep their original models and magic.

Use [native encoding](encoding.md) with `context_range::encode` and
`context_range::encode_options` from `<dacoexec/context_range/encoder.hpp>`.
For [verified incremental decoding](strict-decoding.md), include
`<dacoexec/context_range/decoder.hpp>` and use `context_range::decoder`.
The frame tag selects its history order, including for mixed streams.

## Model and layout

Each compressed frame starts with empty history. Select the longest
available suffix up to the profile order. Use a distinct startup row for
the empty suffix and, in order two, a separate row for the first single
byte. For example, the contexts for `ABAC` in order two are empty, A,
AB and BA. Create rows lazily with 256 unit weights in ascending byte
order. Code the byte using the sum of all smaller weights as its lower
endpoint. Increment only that byte in the selected row. If the total now
exceeds 32768, replace every weight c by ceil(c/2) and recompute the total.
Append the byte to history after updating the row.

The [native envelope](archive-formats.md) begins with ASCII DCR1 and four
zeros. After each tag come little-endian u32 values N, P and IEEE CRC32
of the N plaintext bytes. Tag 01 selects `entropy_coder::range1` (default)
and 02 selects `entropy_coder::range2`. P counts the complete byte-oriented
range stream including its five final shifts. The initial code follows
a zero byte in big-endian order. Decode N symbols, consume every byte and
require a zero terminal code. There is no bit padding. Writers choose RAW
(tag 00) when P would be at least N. Readers allow expanded candidates
and mixed tags. END (ff with three zero fields) requires immediate EOF.

## Limits and publication

The default block is 1 MiB. Both block size and frame limit accept 1 byte through 16 MiB. The latter defaults to 16 MiB
and bounds N and P before interpreting any body. The cumulative `max_output_bytes_`
defaults to UINT64_MAX. Decode checks the budget before expanding each
frame and publishes only CRC-verified frames. Earlier writes remain on
later failures. Client exceptions propagate. A short physical read reports
`truncated_archive`. Short or trailing range data within P reports
`invalid_payload`. The [native error table](archive-formats.md#validation-and-publication)
covers invalid options, header and tag errors, limits and checksum failure.

## Decoder workspace

For frame limit B use `decoder::workspace_size(B)` bytes of caller storage.
This reserves B bytes of plaintext, a two-byte index per possible byte pair,
alignment slack and min(B, 256) + min(B, 65536) rows. Each row has 256
u16 counts and a u32 total. The decoder owns the root row and a presence
bitmap. Only visited rows are constructed in a frame. Worst-case time is
O(256N), including row setup and rescaling.

A work unit takes one range initialization or normalization byte, or
selects one symbol from the active model. The range code persists across
page boundaries. An invalid initial code, impossible interval or nonzero
terminal code reports the start of the coded body. A missing initialization
or normalization byte reports the first missing byte. Surplus data reports
the first unused byte. See the [independent fixtures](../test/fixtures/models/README.md).

## Encoder workspace

The writer checks the selected profile before the first callback.
The first uniform 256-way interval requires one normalization byte.
Together with the five-byte flush this guarantees RAW for N ≤ 6.
The writer skips model setup for those frames. For larger frames the
writer reuses row and index storage across blocks. Each new model
starts with empty history and constructs rows on their first visit.
The model reserves only the rows for the selected order.
With input block limit B, budget two B-byte buffers for staged data and
the candidate. Once B or the actual frame length is reached, equal cost
already selects RAW. The carry cache needs one byte and a pending count.
For order one add min(B, 256) rows and alignment. For order two add
the same index and row storage as the decoder. Compare exact candidates
against the independent range traces, including normalization and carry.
