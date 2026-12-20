# Snappy blocks and framed streams

Include [snappy.hpp](../include/dacoexec/snappy.hpp). This example uses both
representations for a single buffer.

```cpp
#include <dacoexec/snappy.hpp>
#include <vector>

int main()
{
  namespace snappy = dacoexec::snappy;
  std::vector<std::byte> input(65537, std::byte{'A'});
  auto raw = snappy::compress_block(input);
  auto wire = snappy::compress(input);
  return snappy::decompress_block(raw) == input &&
         snappy::decompress(wire, {.max_output_bytes_ = input.size()}) == input ? 0 : 1;
}
```

## Raw blocks

`compress_block` accepts a const byte span and an optional maximum input
size (default 16 MiB). The input must fit in a uint32. `decompress_block`
takes exactly one block as a span. Its `block_decode_options` limit
compressed input via `max_input_bytes_` (default 32 MiB) and plaintext via
`max_output_bytes_` (default 16 MiB). Both operations return owned byte
vectors. There is no checksum or external history.

The [raw format](https://github.com/google/snappy/blob/main/format_description.txt)
starts with the plaintext size in little-endian seven-bit groups with bit
7 set on every nonfinal byte. A prefix uses one through five bytes. Only
four payload bits fit in byte five. The encoder writes minimal prefixes.
The decoder accepts redundant groups within this bound. Empty input
encodes as `00`. Decoding ends when exactly the declared number of bytes
has been produced and the input has been consumed.

Every tag starts with two low bits. Let T be the upper six bits. All
multibyte fields are little-endian.

| Low bits | Length | Following bytes |
| --- | --- | --- |
| 00 | T + 1 when T < 60, otherwise read length minus one from T − 59 bytes | Optional length, then literal bytes |
| 01 | 4 + (T & 7) | Low byte of offset, with T >> 3 supplying the high bits |
| 10 | T + 1 | Two-byte offset |
| 11 | T + 1 | Four-byte offset |

A copy must start within the current block's earlier output. Copying
proceeds forward so overlapping runs work. The encoder tries one recent
candidate per four-byte hash, uses matches of at least four bytes (six
for distant matches) and splits copies at 64 bytes.

## Framing

`compress` and `decompress` take a byte range and return a vector.
`compress_stream` and `decompress_stream` accept a destination after the
source, either an ostream, byte output iterator or sink with
`write(std::span<std::byte const>)`. Sources can be single-pass.
The returned `input_bytes_` and `output_bytes_` include all wire overhead
on the encoded side. `chunks_` counts data chunks including empty ones.
All counters are checked uint64 values.

Select `compress --algorithm snappy` and `decompress --format snappy`.
`--block-size` or `stream_options::block_size_` sets the plaintext chunk
limit from 1 through 65536 bytes (default 65536). `--max-output-size` or
`decode_options::max_output_bytes_` limits cumulative output including
across repeated identifiers, default UINT64_MAX. The CLI accepts framed
streams only and replaces a destination only after success.

The [framing format](https://github.com/google/snappy/blob/main/framing_format.txt)
uses a type byte, a three-byte little-endian body length and the body.
The initial stream identifier `ff 06 00 00 73 4e 61 50 70 59` is required.
Empty streams consist solely of that identifier. Repeated identifiers are
checked, allowing concatenation. Types 80–fe (hex) are skipped incrementally,
including padding. Types 02–7f are unsupported mandatory chunks.
EOF ends the stream at any complete chunk boundary, so removing whole
trailing chunks is undetectable.

Data chunks contain a little-endian masked CRC32C followed by a raw
block (type 00) or stored bytes (type 01). The writer stores bytes on a
tie. A chunk yields at most 65536 bytes. Compute the reflected Castagnoli
CRC of the plaintext with polynomial 82f63b78, initial and final XOR
ffffffff, rotate right 15, and add a282ead8 modulo 2^32 (hex constants).
Each chunk is fully validated before publication. Earlier verified chunks
remain visible to the sink if a later chunk fails.

## Errors

Invalid block settings fail before I/O with `invalid_argument`. Raw input
caps use `capacity_exceeded`. A missing field or incomplete input raises
`truncated_input`, a wrong stream identifier raises `invalid_archive`, and
an unknown mandatory chunk raises `unsupported_coder`. Malformed tags,
lengths, offsets, excess raw bytes and oversized chunks raise
`invalid_payload`. Checksum failures use `checksum_mismatch`. Declared
plaintext is checked against the chunk maximum and then the available
output budget before allocating decoded storage. Exceeding the latter
raises `output_limit_exceeded`. Unrepresentable capacities or counters
raise `numeric_overflow`. Client and allocation exceptions propagate.

## Cost

Time is linear in input plus output. These peak heap formulas count
requested capacities in bytes, excluding allocator rounding, caller
storage and sinks. Stack use is constant. The CRC table occupies 1 KiB
of static storage. No model or history persists across chunks.

* Raw encoding of N bytes requests C(N) = N + floor(N/6) + 32 bytes
  for the result plus four bytes per hash slot. For N > 4 the slot count
  is the next power of two at least min(N,65536), otherwise zero.
  Each match saves at least one byte, paying for a short literal header.
  Longer literal runs amortize their extra header bytes over at least
  61 bytes. The final literal and prefix need at most ten header bytes.
* Raw decoding validates without allocation, then replays into an exact
  plaintext buffer of N bytes.
* Streaming encoding adds a plaintext buffer of the configured maximum B
  to the raw encoder bound at N = B. The encoded candidate remains live
  until the selected representation has been written.
* Streaming decoding stages a stored body directly or holds the raw block
  and its decoded result together. Each byte produced costs at most six
  wire bytes (a five-byte literal header and one payload byte). Thus the
  body after the checksum is bounded by 5 + 6 × 65536 bytes and the
  result by 65536. Skipped bodies require no heap allocation.
* Vector convenience functions also retain the growing output, including
  any temporary capacity during reallocation.

The [fixtures](../test/fixtures/snappy/README.md) include the pinned Go
reference and commands for both directions of live comparison.
