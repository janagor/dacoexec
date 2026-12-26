# Four-state rANS

This scalar coder interleaves four independent byte-normalized rANS
states over one static DAN1 probability model. It uses no SIMD. For
background see [Interleaved entropy coders](https://arxiv.org/abs/1402.3392).

## Encoding

Set each lane to L = 2^23. The state interval between symbols is
[L, 256 L), or [8388608, 2147483648). For model precision p, M = 2^p.
Process original indices i from N−1 down to zero, selecting lane i mod 4.
For a symbol with positive frequency f and cumulative start c, while
state x is at least (L / M) × 256 × f, push x mod 256 onto the shared
stack and replace x with floor(x / 256). Then set x to
floor(x / f) × M + (x mod f) + c. Only the selected lane changes.

Write the four resulting states as little-endian u32 values in lane order
0, 1, 2, 3. Pop the stack into the payload until empty. This reverses
the entire emission sequence, including bytes emitted by one symbol.

For example, force a private payload for input 1 1 0 0 1 0 1 0 1 with
p = 12 and frequencies (4095, 1). Thresholds are 2146959360 and 524288.

| i | Symbol | Lane | Bytes pushed (hex) | Updated state |
|---|---|---|---|---|
| 8 | 1 | 0 | 00 | 134221823 |
| 7 | 0 | 3 | | 8390656 |
| 6 | 1 | 2 | 00 | 134221823 |
| 5 | 0 | 1 | | 8390656 |
| 4 | 1 | 0 | ff 0f | 8392703 |
| 3 | 0 | 3 | | 8392705 |
| 2 | 0 | 2 | | 134254600 |
| 1 | 1 | 1 | 00 | 134254591 |
| 0 | 1 | 0 | ff | 134283263 |

The payload in hex is

```text
ff ff 00 08  ff 8f 00 08  08 90 00 08  01 10 80 00
ff 00 0f ff 00 00
```

## Decoding

Validate all four states against the interval above. For N < 4, every
lane numbered N or higher must equal L. Visit indices i in ascending
order. In lane i mod 4, find the symbol whose cumulative interval
contains slot x mod M. Replace x with f × floor(x / M) + slot − c,
then read bytes from the shared payload while x < L, updating
x to 256 × x + byte. After N outputs, all four states must equal L
and no payload bytes may remain. An invalid state, missing
renormalization byte or trailing payload byte gives `invalid_payload`.

## DAN1 integration

Select `dacoexec::ans::entropy_coder::rans4` in the sequential or
parallel compression options. The CLI accepts `--algorithm rans4` and
rejects `--table-log` for it. The C++ API ignores `table_log_` for both
rANS variants. Scalar rANS remains the default. Older readers reject
the new tag `03`. Each data frame starts fresh, so archives may mix
RAW, scalar rANS (`01`), tANS (`02`) and rANS4 (`03`).

Use `ans::encode(reader, sink, {.coder_ = ans::entropy_coder::rans4})`
with the [native callbacks](encoding.md). Require a complete result before
using the wire bytes. For decoding use [the DAN1 reader](dan1.md).

Follow the [native archive contract](archive-formats.md) for magic,
little-endian frame headers, frame sizes, IEEE CRC32 over plaintext,
END and immediate EOF. For tag `03`, P counts the 16 state bytes and
all renormalization bytes. Before those P bytes, write the same model
as tag `01`. Store precision p as u8, number of present symbols K as
u16, then K entries (u8 symbol, u16 frequency minus one) in strictly
increasing symbol order. Require 1 ≤ K ≤ 256, 1 ≤ p ≤ 16 and frequency
sum 2^p. Cumulative starts are exclusive prefix sums in symbol order.
The writer uses p = 12 and the shared DAN1 normalization rule. Reserve
one slot per present symbol, allocate the remaining slots in proportion
to counts, then distribute rounding residue in descending order of
fractional remainder, breaking ties by lower symbol. Choose RAW whenever
P + 3 + 3K ≥ N. For a one-symbol frame this means RAW through N = 22.

Reject P < 16 and invalid model metadata with `invalid_frame`.
Physical truncation gives `truncated_archive`. A bad CRC gives
`checksum_mismatch`. The decoder enforces the frame and cumulative
output limits (`output_limit_exceeded`) before expanding a frame.
Only verified frames reach the sink. Parallel decoding publishes only
after the whole batch passes. Earlier writes may survive a later error.
Successful statistics include the entire archive on the wire side and
count only data frames.

## Cost

With alphabet size A = 256, encoding takes O(N + A²) time including
largest-remainder normalization. For block bound B the sequential writer
stages up to B input bytes. It builds the candidate only if the model
and four states can fit below the RAW cost. The payload buffer then
holds at most N − (3 + 3K) bytes, including the 16 state bytes. The
writer reverses emitted bytes in place and may reuse the buffer across
frames. Budget for capacity retained from a larger frame, allocator
overhead and overlapping allocations during growth. Fixed workspace
includes the histogram and remainder arrays, normalized model, four
u32 states and up to 771 bytes of serialized metadata.

The [strict decoder](dan1.md#checked-reader) searches cumulative
frequencies for each symbol in O(log A) time. Decoding a frame costs
O(A + P + N log A). Both N and P must fit the configured frame limit B.
Supply B bytes of caller scratch for plaintext. The decoder consumes
input incrementally and keeps fixed state, including the two A-entry
u32 frequency and cumulative tables, the four lanes and bounded model
metadata. Its storage is independent of precision p. No history crosses
a frame boundary.

For ordered encoding, budget one source block and candidate per active
worker. Each completed slot holds just the selected payload or the
original RAW block, plus fixed framing and model storage. The ordered
decoder owns each acquired frame body. For compressed frames this
includes P payload bytes and 3 + 3K model bytes alongside N private
output bytes during verification. RAW frames reuse the acquired bytes.
Source and destination storage belong to the caller.

The [fixture generator](../test/fixtures/rans4/README.md) records independent
wire examples. The [trace test](../test/rans4_tests.cpp) compares every
state and byte after each reverse step, including partial lane groups.
