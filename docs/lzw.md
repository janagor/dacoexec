# DLW1 LZW archives

DLW1 uses a fixed-width 12-bit dictionary in each compressed frame. It
requires a DLW1 reader. GIF, TIFF and Unix compress use incompatible LZW
formats. The CLI identifies DLW1 automatically on decompression.

```sh
dacoexec compress --algorithm lzw --block-size 65536 input.bin output.dlw
dacoexec decompress --max-output-size 1048576 output.dlw restored.bin
```

The vector API materializes a complete archive or its verified bytes.
The sequential views do the same work on demand.

```cpp
#include <dacoexec/lzw.hpp>
#include <dacoexec/views.hpp>
#include <string>

std::string input = "AAAAAAZ";
auto archive = dacoexec::lzw::compress(input, { .block_size_ = 6 });
auto plain = dacoexec::lzw::decompress(archive, { .max_output_bytes_ = 7 });
auto lazy = input | dacoexec::views::encode::lzw()
                  | dacoexec::views::decode::lzw();
```

For incremental output, `lzw::compress_stream` and `lzw::decompress_stream`
take a byte range, a destination and optional settings. Pass a byte
output iterator, an output stream or a sink with
`void write(std::span<std::byte const>)`. Both return input bytes, output
bytes and the data frame count. A decoder verifies a frame before writing
it. Earlier output may survive a later failure. Exhaust the decode view
to check END and exact EOF.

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

`stream_options::block_size_` defaults to 1 MiB and
`decode_options::max_frame_size_` to 16 MiB. Both accept 1 byte through
16 MiB. The decoder checks N and P before staging a frame and checks N
against the remaining `max_output_bytes_` before decoding. The default
total is `UINT64_MAX`. Zero permits only an empty archive.

Let M be the implementation's bytes per ordered map node, mapping a
parent code and suffix byte to a child code. For block limit B,
streaming encoding uses **B + ceil(3N / 2) + min(N − 1, 3840) × M + O(1)**
bytes for a data frame. The input block, candidate and dictionary coexist.
Each code consumes at least one source byte.

Streaming decode uses **P + N + 4096 × sizeof(phrase) + O(1)** bytes
for the staged body, verified output and parent table. Each entry holds
a 16-bit parent, a 16-bit length and a byte suffix. The longest possible
phrase has 3841 bytes. The decoder checks the entire expansion against
the remaining output before following parent links iteratively and
writing backwards into the output buffer.

These formulas exclude caller storage, spare capacity and allocator
overhead. Views may also retain a serialized frame or previous decoded
block. Vector APIs retain the full result.

## DLW1 reader migration

Replace the vector, range and decode view entry points with an incremental
frame reader. Keep the 256 literal entries implicit. Store the remaining
3840 entries as two 32-bit slice coordinates each in the decoder. A
dictionary phrase spans the previous plaintext phrase and the first byte
of its successor. At most 30720 bytes of table storage on conventional
ABIs, fixed protocol state and one caller-owned plaintext frame of up
to 16 MiB suffice. One input byte can finish at most one 3841-byte
expansion. Validate missing and forward codes, expansion capacity and
the last nibble before publication. Test the independent literal, RAW,
tie and repeat fixtures, string dictionary and saturation chain.
