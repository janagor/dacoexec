# DLW1 LZW archives

DLW1 uses a fixed-width 12-bit dictionary in each compressed frame. It
requires a DLW1 reader. GIF, TIFF and Unix compress use incompatible LZW
formats. The CLI identifies DLW1 automatically on decompression.

```sh
dacoexec compress --algorithm lzw --block-size 65536 input.bin output.dlw
dacoexec decompress --max-output-size 1048576 output.dlw restored.bin
```

Use [native encoding](encoding.md) with `lzw::encode` and
`lzw::encode_options` from `<dacoexec/lzw/encoder.hpp>`. The reader is
`lzw::decoder` in `<dacoexec/lzw/decoder.hpp>`. See the
[strict incremental protocol](strict-decoding.md). A frame is verified
before publication. Earlier frames survive a later failure.

## Wire layout

The [archive envelope](archive-formats.md) starts with
`44 4c 57 31 00 00 00 00` in hex. Each frame has a one-byte tag followed by
three unsigned little-endian 32-bit fields for the original size N, body
size P and IEEE CRC32 over the original bytes.

| Tag (hex) | Body |
| --- | --- |
| `00` RAW | N unchanged bytes, P = N |
| `01` LZW | P bytes of packed codes producing N bytes |
| `ff` END | All fields zero after the tag, no body and immediate EOF |

Each compressed frame starts with the 256 single-byte strings at codes
0 through 255. The encoder emits the longest known phrase, then adds
that phrase plus the next byte when one is available. It assigns codes
256 through 4095 in order. The dictionary freezes when full and resets
at the next frame. There are no control codes.

The first code must be a literal. For every subsequent code the decoder
inserts the previous phrase followed by the first byte of the current
phrase if space remains. The only legal reference to an unassigned code
is the next free index. In that case the current phrase equals the
previous phrase followed by its own first byte.

Each code occupies 12 bits, most significant bit first. Decoding stops
after N bytes. An odd count of codes requires exactly four zero bits at
the end and an even count requires none. Unavailable codes, short codes,
incorrect padding, extra bytes or failure to produce exactly N bytes give
`invalid_payload`. Short reads of the declared body give `truncated_archive`.

For `AAA`, codes 65 and 256 pack into `04 11 00`. The encoder selects RAW
when P ≥ N, including this tie. Readers accept valid compressed bodies
with P ≥ N within the configured limits. For six A bytes, the
[independent fixture](../test/fixtures/lzw/README.md) uses codes 65,
256 and 257. Its five-byte body ends in four zero padding bits.

```text
44 4c 57 31 00 00 00 00
01 06 00 00 00 05 00 00 00 7e de 1c aa
04 11 00 10 10
ff 00 00 00 00 00 00 00 00 00 00 00 00
```

## Bounds and memory

`encode_options::block_size_` defaults to 1 MiB and
`lzw::limits::max_frame_size_` to 16 MiB. Both accept 1 byte through
16 MiB. The decoder checks N and P before reading a body and checks N
against the remaining `max_output_bytes_` before decoding. The default
total is `UINT64_MAX`. Zero permits only an empty archive.

Let M be the implementation's bytes per ordered map node, mapping a
parent code and suffix byte to a child code. For block limit B,
streaming encoding uses **B + (N − 1) + min(N − 1, 3840) × M + O(1)**
bytes for a data frame. The input block, candidate and dictionary coexist.
Each code consumes at least one source byte.

These formulas exclude spare capacity and allocator overhead.

## DLW1 reader

The incremental reader replaces the vector, range and decode view entry points.
The 256 literal entries are implicit. Each live extension stores a
16-bit prefix, a 16-bit length and a byte suffix. The reader follows
prefixes backwards to fill the checked destination phrase. The same
[GIF](gif.md) dictionary code supports a variable literal alphabet and
two reserved control codes. Both readers use a fixed 4096-slot table
(24,576 bytes on Linux x86-64) and populate extensions on demand.
For DLW1, fixed protocol state and one caller-owned plaintext frame of up
to 16 MiB suffice. One input byte can finish at most one 3841-byte
expansion. The reader checks missing and forward codes, expansion
capacity and the last nibble before publication. Tests cover independent
literal, RAW, tie and repeat fixtures, a string dictionary and a saturation
chain.

## DLW1 writer

The native callback writer replaces the vector, range and encode view
interfaces. It uses the greedy parser with the bounded MSB-first
field writer. A candidate of N − 1 bytes suffices because the first tie
selects RAW. This removes the expanded reservation and its overflow check.
The ordered dictionary remains limited to 3840 extension entries and can
propagate allocation failures. The native loop checks callback errors, short writes and
byte limits. Tests compare packed codes with the independent
pair packer and test the three-byte tie and six-byte repeat fixtures.
