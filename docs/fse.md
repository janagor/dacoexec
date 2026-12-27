# DFE1 Finite State Entropy archives

Use DFE1 to exchange compressed frame bodies with the
[pinned standalone FSE implementation](../test/fixtures/fse/README.md).
The C++20 library itself has no dependency on that implementation.

Use `fse::encode` from `<dacoexec/fse/encoder.hpp>` with [source and sink callbacks](encoding.md).
Use `fse::decoder` from `<dacoexec/fse/decoder.hpp>` with
[caller-owned scratch](strict-decoding.md). For a configured frame limit B
allocate `fse::decoder::workspace_size(B)` bytes once before reset.

```sh
dacoexec compress --algorithm fse --block-size 1048576 input.bin output.dfe
dacoexec decompress --max-output-size 16777216 output.dfe restored.bin
```

The CLI detects DFE1 on input. The `--table-log` option remains exclusive to
DAN1 tANS. The [DAN1 tANS format](tans.md) retains its single state and MSB-first
bits. DFE1 excludes Zstandard frames.

## Layout

Use the [native archive envelope](archive-formats.md). Write `44 46 45 31 00
00 00 00`, then frames with a tag and little-endian u32 values N, P and CRC32
over the N original bytes. Tag 00 copies P = N raw bytes. Tag 01 carries
exactly P bytes of standalone FSE data, including its count header. Tag ff
has zero fields and requires immediate EOF. Only the tag 01 body can be
passed to standalone `FSE_decompress`.

Each frame starts fresh. The encoder uses table log 10, reserving one slot
per observed byte and distributing the rest proportionally by largest
remainder with ascending byte tie breaks. It uses RAW for inputs of at most
two bytes, singleton alphabets and candidates of size P ≥ N. Standalone
`FSE_compress2` results 0 and 1 designate special cases outside the body
format. A decoder accepts larger valid bodies within the configured limits.

### Counts and spread

The header follows the [FSE probability description in RFC 8878 §4.1](https://www.rfc-editor.org/rfc/rfc8878.html#section-4.1).
Read low bits first. The first nibble gives table log minus 5. Accept logs
5 through 12. Start with L = 2^log slots remaining. Each count plus one
uses a variable-width field based on the remaining slots. Zero counts
are followed by groups of two bits giving additional skipped symbols,
continuing after each group of three. Stop when the absolute counts sum
to L and advance to the next byte. Require 2–256 active symbols.

Place −1 counts at the high end of the spread table in descending slots
as symbols increase. Place positive counts from position zero, stepping by
L/2 + L/8 + 3 modulo L and skipping those reserved slots.

### Two lanes

Number symbols from zero. The first lane carries even positions and the
second carries odd ones. Encode from the end, initializing each lane with
the first spread row of its final symbol. Append transition bits low
bit first. Flush the second lane followed by the first, each in log bits,
then append a one-bit marker and zero-fill the last byte.

Decode backwards from the highest set bit of the final byte, reading the
first lane state first. For frequency f (one for a −1 count) and zero-based
occurrence j in spread order, take rank r = f + j and width w = log −
floor(log2 r). The next row is r × 2^w − L plus the next w bits.
Require N ≥ 3 and exactly N symbols. On the last symbol of each lane,
require j = 0 and consume no transition bits. Reject leftover bits,
missing markers, short fields or invalid states as `invalid_payload`.
Verify CRC before publishing any output for this frame.

For 32 repetitions of `00 01`, the [reference archive](../test/fixtures/fse/binary.dfe)
has N = 64, P = 14 and the following compressed body in hex.

```text
15 e0 ff 10 55 55 55 55 55 55 d5 05 00 04
```

## Streaming and limits

The default encoder block is 1 MiB. Both block size
and frame limit range from 1 byte to 16 MiB. The decoder applies the
frame limit to both N and P, then checks the remaining total output
before decoding. The total defaults to UINT64_MAX. Zero allows only empty
output. Earlier verified writes can survive a later frame failure.

For staged block size B, budget B plus candidate capacity and workspace
on encode. At log 10 the count header fits in 417 bytes (four log bits
plus at most 13 bits per symbol including zero runs). Two flushed states
and at most ten bits per other symbol plus the marker need at most
ceil((10N + 1)/8) bytes. Stop at N bytes when deciding RAW. The encoder uses 1024 unsigned states, three unsigned values
per symbol, up to 1024 spread bytes and fixed 256-entry histogram,
normalization and occurrence arrays. Decoding uses two B-byte buffers plus at
most 4096 transition rows, 4096 spread bytes and fixed 256-entry counts
and occurrence arrays. Each transition stores a byte, a 16-bit base,
an 8-bit width and a flag with platform padding. See the [memory accounting rules](archive-formats.md#sequential-working-memory)
for vector capacities and caller-owned output.

## Checked decoding

The reverse stream requires the end marker before reading either starting
state. Use 2B bytes of caller workspace for a configured frame limit B.
Stage at most P bytes in slices up to 4096, leaving N private bytes for
the verified frame. Read bounded count fields and construct at most 4096
transitions with a fixed 256-entry alphabet. Charge one transition per
decoded symbol and verify CRC before publication.

Track bytes taken separately from bits interpreted. For reverse fields
report the wire bit position while charging logical progress in decoding
order. Use the independent [FSE blocks](../test/fixtures/fse) at all eight
logs, both lane parities and the malformed [decoder corpus](../fuzz_test/corpus/fse_decoder).

## Checked encoding

The writer counts a bounded frame, normalizes to 1024 slots, places
states in a fixed table and writes the header and both lanes into one
candidate. It stops at N bytes, including when a partial field fills
the last byte. The encoder then has enough information to choose RAW.
This bounds requested frame buffers by 2B without changing any emitted
bytes. Verify against the pinned count headers, the exact binary archive,
both lane parities and the RAW size tie at N = 7.

## Offline reference replay

When Python is available, the native Clang fuzz build registers
`fuzz.fse_decoder_reference` and `fuzz.fse_encoder_reference`. The
[host-only Python reader](../fuzz_test/fse_reference.py) represents
each body as one integer and checks the pinned standalone blocks at
all eight table logs. It compares acceptance and verified prefixes on
the committed and generated decoder corpora. It also checks framing,
integrity and plaintext for archives produced by the cross-codec
encoding schedules. These tests run without the upstream binary.
Use the separate `interop.fse` test for a live upstream comparison
when the pinned standalone tool is available.
