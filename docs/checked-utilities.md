# Checked block and integer operations

Each checked operation returns `result<T>` or `result<void>`.
Check `error_if()` before using output. A failure identifies the
operation with `field_` and the reason with `code_`. A missing input
field can include its bit position. Caller-owned spans must stay valid
through the operation. Keep inputs, outputs and scratch disjoint unless
an operation explicitly supports in-place use. Allocation failures and
exceptions from host iterators propagate normally.

## Inverse Burrows–Wheeler transform

A block needs the last column and the original row index. Reject inputs
larger than 16 MiB and indices outside the column, including any
nonzero index for the empty block. The caller supplies N bytes of
output and 4N bytes of unaligned scratch for occurrence indices. The
fixed state contains 256 bucket counters. Reuse the reverse walk from
DBR1. A periodic column can have a short cycle, so walk the full block
length. Test binary strings through length ten against explicit rotations,
the 16 MiB boundary, invalid indices, short buffers and empty blocks.

The direct API replaces the inverse block view. Its clients include the
matrix benchmark, installed and embedded examples, range tests and the
two BWT fuzz targets. BZh uses a different, forward traversal.

## Forward Burrows–Wheeler transform

For N input bytes the caller supplies N bytes for the last column.
Return the original row, with zero for empty input. Preserve stable
ordering of equal rotations. Check the 16 MiB ceiling and output size
before allocating. The common sorter uses at most 12N + 4 max(N, 256)
bytes of indices. Allocation can throw. The BZh and DBR1 writers keep
their existing lifetime split between sorting and allocating the column.
Compare explicit rotation orders, banana, the limit and short outputs.
Switch the block, view, matrix and consumer clients together.

## Move-to-front decoding

Every rank is valid. Recover N bytes in N caller bytes with one local
256-byte permutation. Allow identical input and destination or disjoint
storage. Check capacity before changing either. The block starts with
the identity permutation. Keep the infallible rank mapping view and
the DBR1 and BZh permutation implementation. Exercise every rank,
a linked-list oracle, shared views, both orders of the round trip, the
matrix benchmark, installed clients and one-short storage.

## Move-to-front encoding

Use the same 256-byte local permutation and capacity check in the
opposite direction. Preserve repeated-symbol rank zero and test
every possible byte. Compare the in-place mapping against the linked
list and independent expected ranks. The forward operation has the
same block, range, benchmark, fuzz and installed clients as decoding.

## Numeric reconstruction

Restore residual words with cumulative differences, second differences
or XOR. Preserve modular wrap at 8, 16, 32 and 64 bits, including the
first two words and raw floating-point bit patterns. Use the same
destination in place or disjoint storage. Byte and bit planes need
disjoint spans and element widths of 1, 2, 4 or 8 bytes. Reject an
incomplete element before reconstructing any output. Both families
need only the input length in output bytes and constant local state.

Compare the inverse modes with independent word accumulators, exact
plane fixtures and a bit-by-bit oracle. Test the one-short destination
on each family. Update numeric tests, matrix benchmarks, both fuzz
targets, memory checks, consumer fixtures and the numeric guide.

## Numeric encoding

`numeric::differences`, `second_differences` and `xor_previous` use one word per
input word. Retain the prior word and difference, reducing modulo the word width.
Permit in-place predictors. Byte and bit shuffles need disjoint equal-length
buffers. Validate whole elements and destination capacity before writing. Compare
with known modular sequences, scalar transpositions and unaligned byte spans.

## Packing input

`packing::unpack`, `decode_for` and `decode_simple8b` each consume one
complete byte span, an out-of-band word count, limits and a caller destination.
Preflight the input and word caps, representation and storage before expanding.
Require exact extents, minimal frame widths, no reference overflow and zero
padding. The caller supplies 8 bytes per output word. Validation may use the
output as scratch, with only constant scalar state beyond it. Accept the output
only on success. Compare with the bit-at-a-time oracle, 128-word frame
boundaries and the sixteen InfluxDB selector fixtures.

## Packing output

`pack`, `encode_for` and `encode_simple8b` write disjoint caller spans and
return the byte count on success. Bounds for n words are ceil(nw / 8),
8n + 9 ceil(n / 128) and 8n bytes respectively. Check the real destination
as each group is produced. Reject widths above 64 and unrepresentable
fields. Compare exact output and one-short buffers across all widths,
frame boundaries and Simple-8b selectors.

## Time-series input

`timeseries::decode` takes a complete byte span, count, destination and
limits. Recover timestamps, signed interval changes and exact XOR windows
in constant scratch plus the caller's `sizeof(sample)` bytes per point.
Reject nonminimal fields, invalid windows, overflow and bad padding. Use
the independent 88-block fixture, every short truncation, bit splits and
invalid time changes. Start with a shared MSB-first cursor for later integer
and public bit operations. Invalid widths and overreads preserve position.

## Time-series output

`timeseries::encode` needs at most 19 bytes per point in a disjoint caller
span. Keep one partial MSB-first byte, the interval predictor and the XOR
window. Emit shortest changes, reject backwards ticks and unrepresentable
changes, and check remaining capacity without overflowing a bit count. The
encoded byte count is valid on success. Exercise the independent vectors,
exact and short output, and a zero-capacity empty block.

## Bit and integer input

Expose the bounded MSB-first cursor already used by the time-series reader.
A reset validates the declared bit extent. A failed field read consumes none
of that field. Scalar integer operations may consume earlier fields in the
same codeword. Preserve the bit offset of the first missing bit, invalid
group or overflowing field. Validate unary limits and parameters, including
for empty sequences. Supply caller-owned word spans for sequences. Only
successfully reconstructed words are stored. No dynamic workspace is needed.

Cover Gamma, Delta, Rice, Golomb, Fibonacci, Omega, Exp-Golomb, unsigned and
signed LEB128, VarInt and ZigZag-ULEB128. Replace fallible decoding views
with explicit scalar and sequence operations. Test every hand-coded short
prefix, unary boundaries, overlong fields and pinned Python streams. Retain
infallible ZigZag mapping and use a checked inverse positive mapping.

## Bit and integer output

Expose the same one-byte writer used by time-series encoding for spans and
native output iterators. A span reports exhaustion as `capacity_exceeded`.
A throwing host cursor propagates its exception and retires the writer.
Validate widths before writing, preserve idempotent padding and the move
contract, and replace the bool assignment adaptor with explicit writes.

Return results from scalar integer writes and sequence loops. Support
single-pass sources with no staging, including ZigZag transforms. Check
the shift, divisor or order even for empty ranges. Keep at most four
Omega segments or 92 Fibonacci digits. Limit unary output on bounded sinks
by actual span capacity. Check the positive mapping at UINT64_MAX. Compare
with the bit packer, independent integer fixtures, short buffers and host
failure tests.

## Host block views

`views::blocks(n)` partitions normalized byte ranges into vectors. Validate n
before acquiring input, then reuse the existing lazy single-pass chunk cursor.
Retain one vector with an initial reservation of at most 4096 bytes and
checked growth up to n. A view may allocate and propagate source exceptions.
The public items carry no sequence numbers. Keep sequence metadata only in
ordered execution. Check moves, proxy input, short tails, zero, huge sizes,
source failure and staged memory. Exercise buffered bytes by joining these
blocks, removing the second private staging implementation.
