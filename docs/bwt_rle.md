# DBR1 block-sorting archives

DBR1 combines the Burrows–Wheeler transform (BWT), move-to-front (MTF)
and run-length encoding (RLE) in one frame. It has its own wire format
and requires a DBR1 reader. It is incompatible with bzip2 and DRL1.
The CLI detects DBR1 automatically when decompressing.

```sh
dacoexec compress --algorithm bwt-rle --block-size 65536 input.bin output.dbr
dacoexec decompress --max-output-size 1048576 output.dbr restored.bin
```

Use [strict decoding](strict-decoding.md) with `bwt_rle::decoder` in
`<dacoexec/bwt_rle_decoder.hpp>`. Each frame passes its CRC check
before publication. Earlier frames survive later errors. Supply END
and exact EOF to complete the archive.

## Layout

The [archive envelope](archive-formats.md) starts with
`44 42 52 31 00 00 00 00` in hex. Each frame has a one-byte tag followed by
three little-endian u32 values giving the plaintext size N, body size P
and IEEE CRC32 of the original N bytes.

| Tag (hex) | Body |
| --- | --- |
| `00` RAW | N unchanged bytes, P = N |
| `01` compressed | A little-endian u32 primary row and P − 4 bytes of RLE packets |
| `ff` END | All fields zero after the tag, no body and immediate EOF |

Each compressed frame starts fresh. Sort the N cyclic rotations
lexicographically, breaking ties by ascending start offset. Store the
zero-based row of offset 0. For every byte in the last column, emit its
zero-based rank in an initially ascending list of all 256 bytes, then
move it to the front. Encode the ranks with [RLE packets](rle.md)
without any intermediate archive headers. The encoder selects RAW if
the four row bytes and packets together cost at least N bytes. Readers
accept larger compressed bodies within the configured limits.

To decode, validate the primary row is less than N, consume all packets
and expand exactly N ranks. Check each packet against the remaining
output before expansion. Invert MTF to restore the last column, then
invert BWT for exactly N steps, allowing short cycles on periodic data.
A missing or out-of-range row, incomplete packet, extra packet or
incorrect rank count in a complete body gives `invalid_payload`.
A short read of the declared body gives `truncated_archive`. Changing
an in-range row can produce a different rotation, which the plaintext
CRC checks.

For eight copies of `ba`, the primary row is 8. The last column contains
eight b bytes then eight a bytes. Each half produces rank 98 and seven
zeros, encoded as `00 62 84 00`. The [independent fixture](../test/fixtures/bwt_rle/README.md)
contains this complete archive in hex.

```text
44 42 52 31 00 00 00 00
01 10 00 00 00 0c 00 00 00 6f 19 55 37
08 00 00 00 00 62 84 00 00 62 84 00
ff 00 00 00 00 00 00 00 00 00 00 00 00
```

## Bounds and memory

`stream_options::block_size_` defaults to 1 MiB and
`limits::max_frame_size_` to 16 MiB. Both accept 1 byte through
16 MiB. N and P must each be positive and within the frame limit before
the decoder reads the body. The remaining `max_output_bytes_` must
cover N before decoding. Its default is `UINT64_MAX`. Zero permits only
an empty archive.

### Encoder workspace

The range, stream and view writers currently rely on throwing BWT size
and packet capacity checks. Validate block size before sorting. Pass the
checked packet writer the four-byte primary row as its prefix, then use
the native frame writer to compare the entire candidate to RAW.

For block limit B and input size N ≤ B, allow
**B + C(B) + max(12N + 4 × max(N, 256), 5N) + O(1)** bytes of requested
storage, where C(B) = 4 + B + ceil(B / 128). This includes a retained
candidate while sorting later blocks. The staged input coexists first
with three arrays of N 32-bit indices and a count array, then with the
sorted offsets and last column. MTF replaces the column in place.
Sorting takes O(N log N) time. Check row ordering against independent
sorted rotations and verify the full RAW tie and periodic archives.

### Decoder workspace

Decoding takes O(N + P) time. For a configured frame limit B use
`decoder::workspace_size(B)` caller bytes, exactly 6B. This holds the
N-byte private plaintext, N ranks converted in place to the last column
and 4N occurrence bytes. The fixed decoder includes a 256-byte MTF list
and a 1024-byte cumulative starts table. No input page is retained.

The reader checks the primary row and packets directly on input pages.
An invalid row reports `field::primary_row` at its first bit. Each control
is checked against the remaining wire and column space before expanding
at most 130 ranks. Only the final reverse walk produces plaintext. It
advances at most 4096 rows per work unit, even at EOF. The
[independent frames](../test/fixtures/bwt_rle) cover the RAW tie,
expanded packet body and periodic rotations.
