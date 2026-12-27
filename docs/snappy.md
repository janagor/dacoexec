# Snappy blocks and framed streams

For exception-disabled decoding include
[snappy/decoder.hpp](../include/dacoexec/snappy/decoder.hpp) and follow
the [incremental protocol](strict-decoding.md). Both decoders report
`input_bytes_`, `decoded_bytes_` and `delivered_bytes_`. For example,
the following code checks an independent block containing five copies
of A.

```cpp
#include <dacoexec/snappy/decoder.hpp>
#include <array>
#include <span>

int main()
{
  namespace snappy = dacoexec::snappy;
  constexpr std::array<unsigned char, 5> wire{5, 0, 65, 1, 1};
  std::array<std::byte, 5> scratch{}, output{};
  snappy::block_decoder decoder;
  if (!decoder.reset({ .max_output_bytes_ = 5 }, scratch).has_value()) { return 1; }
  auto const done = decoder.step(std::as_bytes(std::span(wire)), true, output, 32);
  return done.has_value() && *done.value_if() == dacoexec::step_status::done
         && output.back() == std::byte{'A'} ? 0 : 1;
}
```

## Raw blocks

Include `<dacoexec/snappy/encoder.hpp>` for [native encoding](encoding.md).
`encode_block` consumes one block through EOF. Its
`block_encode_options` cap plaintext at 16 MiB by default. The writer
reads at most one byte past the smaller of that limit and `UINT32_MAX`
to check for EOF. Excess input gives `input_limit_exceeded` when the
configured limit binds, or `capacity_exceeded` when the format limit
is smaller. No block is written on either failure.

`block_decoder` accepts one block through EOF. Its `block_limits` cap compressed input
via `max_input_bytes_` (default 32 MiB) and plaintext via
`max_output_bytes_` and `max_block_size_` (default 16 MiB each).
Raise both plaintext limits for larger blocks. There is no checksum
or external history. A valid block stays private until EOF and
`verified_bytes_` remains zero.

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

Use `encode` with `encode_options` to emit the identifier and independently
checksummed data chunks. Completed streams report one frame. Each
completed chunk increments `blocks_`.
The framed `decoder` checks each chunk before publication. Its
`blocks_` counter includes empty data chunks and `frames_` counts
valid stream identifiers. `verified_bytes_` advances after each
successful chunk CRC. One work unit handles a field byte, chunk
header, transition or at most 4096 bytes of expansion, skipping,
checksum calculation or output.

Select `compress --algorithm snappy` and `decompress --format snappy`.
`--block-size` or `encode_options::block_size_` sets the plaintext chunk
limit from 1 through 65536 bytes (default 65536). `--max-output-size` or
`limits::max_output_bytes_` limits cumulative output including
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

Invalid block settings fail before I/O with `invalid_argument`. Raw decoder input
caps and short workspaces use `capacity_exceeded`. A missing field
returns `truncated_input` at EOF. A wrong identifier returns
`invalid_archive` and an unknown mandatory chunk returns
`unsupported_coder`. Malformed tags, lengths, offsets, excess raw bytes
and oversized chunks give `invalid_payload`. Checksum failures use
`checksum_mismatch` at the checksum word. Invalid sizes point to the
prefix or length field and invalid operations to the tag. The decoder
checks declared plaintext against the chunk maximum and then the available
output budget before expansion. Exceeding the latter gives
`output_limit_exceeded`. Unrepresentable capacities or counters
give `numeric_overflow`.

## Cost

Time is linear in input plus output. These peak heap formulas count
requested capacities in bytes, excluding allocator rounding, caller
storage and sinks. Stack use is constant. The CRC table occupies 1 KiB
of static storage. No model or history persists across chunks.

* Raw encoding of N bytes requests C(N) = N + floor(N/6) + 32 bytes
  for the candidate plus four bytes per hash slot. Source staging
  adds N bytes, excluding spare vector capacity. For N > 4 the slot count
  is the next power of two at least min(N,65536), otherwise zero.
  Each match saves at least one byte, paying for a short literal header.
  Longer literal runs amortize their extra header bytes over at least
  61 bytes. The final literal and prefix need at most ten header bytes.
* Raw decoding uses the smaller plaintext limit as its caller workspace.
  The decoder does not allocate.
* Streaming encoding stages B plaintext bytes and uses the raw
  candidate and hash bounds at N = B. The encoded candidate remains live
  until the selected representation has been written.
* Framed decoding requires caller workspace of min(65536, output limit)
  bytes. Each byte produced costs at most six wire bytes (a five-byte
  literal header and one payload byte). The body after the checksum is
  bounded by 5 + 6 × 65536 bytes. Both data and skipped bodies are
  consumed incrementally without allocating or staging the wire.

The [fixtures](../test/fixtures/snappy/README.md) include the pinned Go
reference and commands for both directions of live comparison.
