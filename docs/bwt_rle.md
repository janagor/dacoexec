# DBR1 block-sorting archives

DBR1 combines the Burrows–Wheeler transform (BWT), move-to-front (MTF)
and run-length encoding (RLE) in one frame. It has its own wire format
and requires a DBR1 reader. It is incompatible with bzip2 and DRL1.
The CLI detects DBR1 automatically when decompressing.

```sh
dacoexec compress --algorithm bwt-rle --block-size 65536 input.bin output.dbr
dacoexec decompress --max-output-size 1048576 output.dbr restored.bin
```

This example writes one compressed frame followed by a RAW tail.

```cpp
#include <dacoexec/bwt_rle.hpp>
#include <dacoexec/views.hpp>
#include <string>

std::string input = "babababababababaZ";
auto archive = dacoexec::bwt_rle::compress(input, { .block_size_ = 16 });
auto plain = dacoexec::bwt_rle::decompress(archive, { .max_output_bytes_ = 17 });
auto lazy = input | dacoexec::views::encode::bwt_rle({ .block_size_ = 16 })
                  | dacoexec::views::decode::bwt_rle();
```

The vector API materializes the entire result. For incremental output,
`bwt_rle::compress_stream` and `bwt_rle::decompress_stream` take a byte
range, a destination and optional settings. Pass an output iterator,
an output stream or a sink with `void write(std::span<std::byte const>)`.
Statistics include input and output bytes and the number of data frames.
Each decoded frame passes its CRC check before publication. Earlier
verified writes may survive a later error. Exhaust the single-pass decode
view to validate END and exact EOF.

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
`decode_options::max_frame_size_` to 16 MiB. Both accept 1 byte through
16 MiB. N and P must each be positive and within the frame limit before
the decoder stages the body. The remaining `max_output_bytes_` must
cover N before decoding. Its default is `UINT64_MAX`. Zero permits only
an empty archive.

For block limit B, streaming compression uses at most
**B + max(12N + 4 × max(N, 256), 5N, N + C) + O(1)** bytes of live buffers,
where C = 4 + N + ceil(N / 128) is the candidate reservation. The staged
input coexists first with three arrays of N 32-bit indices and a count
array, then with the sorted offsets and last column. Finally MTF replaces
the column in place and the packet writer fills the candidate directly.
Sorting takes O(N log N) time.

Streaming decompression takes O(N + P) time and uses
**P + 6N + O(1)** bytes for the staged body, N ranks overwritten in place
with the last column, 4N bytes of occurrence ranks and N restored bytes.
Fixed storage includes the 256-byte MTF list and 1,024-byte cumulative
starts table. These bounds exclude caller storage, spare capacity and
allocator overhead. Views may also retain a serialized frame or the
previous decoded block.

## Checked decoder design

The DBR1 range, stream and view readers currently rely on exceptions
from the envelope, primary row, rank packets and CRC checks. The native
frame driver can own the envelope, RAW, limits, CRC and publication.
For a configured frame limit B, reserve 6B caller bytes. Use N bytes for
private plaintext, N bytes for ranks converted in place to the last
column and 4N bytes for occurrence indices stored as bytes. Decode the
four-byte primary row and packets directly from input pages. Reject an
invalid row at its first bit, then check every packet against the remaining
wire and column sizes. Only the final reverse walk produces plaintext.
Split the walk into at most 4096 rows per work unit, even at EOF.

Use the [independent frames](../test/fixtures/bwt_rle) for the RAW tie,
expanded packet body and periodic rotations. Cross-check the intermediate
column against the standalone BWT and MTF operations. The isolated BWT
interface, its transform views and the bzip2 writer are separate callers.
