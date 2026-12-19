# DRL1 run-length archives

DRL1 compresses consecutive equal bytes. It is a dacoexec format with its
own magic and packet rules. Readers for DHF1, DAN1 or DAC1 reject DRL1.
The CLI selects the decoder from the archive header.

```sh
dacoexec compress --algorithm rle --block-size 65536 input.bin output.drl
dacoexec decompress --max-output-size 1048576 output.drl restored.bin
```

The following C++20 example uses the vector and lazy interfaces.

```cpp
#include <dacoexec/rle.hpp>
#include <dacoexec/views.hpp>
#include <string>

std::string input = "AAAAB";
auto archive = dacoexec::rle::compress(input, { .block_size_ = 4 });
auto restored = dacoexec::rle::decompress(archive, { .max_output_bytes_ = 5 });
auto lazy = input | dacoexec::views::encode::rle()
                  | dacoexec::views::decode::rle();
```

For incremental output, `rle::compress_stream` and `rle::decompress_stream`
take a byte range, destination and optional limits or block size. They
return input bytes, output bytes and data frame count. Destinations may
be byte output iterators, output streams or sinks with
`void write(std::span<std::byte const>)`. Decode verifies each complete
frame before writing. Earlier verified output can survive a later error.
Exhaust a decode view to check END and exact EOF.

## Wire layout

The eight-byte header is `44 52 4c 31 00 00 00 00` in hex. Each frame has a
one-byte tag, followed by three little-endian 32-bit unsigned integers
giving the original size N, body size P and IEEE CRC32 of the original
bytes. P counts every byte following the frame header up to the next frame.
No packet spans frames. See the [common envelope](archive-formats.md) for
the checksum definition and rejection codes.

| Tag (hex) | Body |
| --- | --- |
| `00` RAW | N unchanged bytes, P = N |
| `01` RLE | P bytes of packets expanding to exactly N bytes |
| `ff` END | All three integers zero, no body and immediate EOF |

The first byte of each packet is an unsigned control value C.

- For 0 through 127, copy the next C + 1 literal bytes.
- For 128 through 255, repeat the next byte C − 125 times (3 through 130).

The encoder starts a repeat at three equal bytes. It takes up to 130
equal bytes, then evaluates the remaining input again. For instance, 132
copies of A become `ff 41 01 41 41`. A literal packet stops at 128 bytes or
before the next repeat. The encoder selects RLE only when P < N.
For `AAAB`, the candidate `80 41 00 42` ties the original four bytes,
so the frame uses RAW. The decoder accepts any complete packet sequence
within the limits, even when P ≥ N. Short packets, excess output, extra
packets or too few decoded bytes in a complete body give `invalid_payload`.
A short read of the declared body gives `truncated_archive`.

The complete [independent fixture](../test/fixtures/rle/README.md) for
`AAAA` has CRC32 `9b0d08f1` and a two-byte body.

```text
44 52 4c 31 00 00 00 00
01 04 00 00 00 02 00 00 00 f1 08 0d 9b
81 41
ff 00 00 00 00 00 00 00 00 00 00 00 00
```

## Bounds and memory

`stream_options::block_size_` defaults to 1 MiB and
`decode_options::max_frame_size_` to 16 MiB. Each option accepts 1 byte
through 16 MiB. The decoder checks both N and P against that frame limit
before staging the body. It checks N against the remaining
`max_output_bytes_` before decoding and each packet against remaining
frame capacity before expanding. The default total is `UINT64_MAX`.
Zero permits only the empty 21-byte archive.

For input block limit B and N ≤ B, the streaming encoder budgets
**B + N + ceil(N / 128) + O(1)** bytes. The staged input and candidate
are live together. Each repeat saves at least one byte, enough for a
preceding partial literal control. Full literal packets add one control
per 128 bytes. The candidate needs no extra temporary buffer.
The streaming decoder uses **P + N + O(1)** bytes, moving the payload
directly into the output for RAW. Packet workspace is constant. These
figures exclude caller storage, allocator overhead and spare capacity.
Account for overlapping allocations during vector growth. Views may also
retain a serialized frame or the previous decoded block while loading the
next one. Vector APIs additionally retain the complete result.
