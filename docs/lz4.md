# Raw LZ4 blocks

The caller supplies the exact extent of one independent
[LZ4 block](https://github.com/lz4/lz4/blob/ebb370ca83af193212df4dcbadcc5d87bc0de2f0/doc/lz4_Block_format.md)
and an output ceiling. The decoded vector's size is the actual length.
There is no header, checksum, end marker, frame or CLI selector.
A different extent can describe another valid block, so the surrounding
protocol must supply the boundary and any integrity checks.

```cpp
#include <dacoexec/lz4.hpp>
#include <vector>

int main()
{
  std::vector<std::byte> input(300, std::byte{'A'});
  auto wire = dacoexec::lz4::compress_block(input);
  auto plain = dacoexec::lz4::decompress_block(wire,
    { .max_input_bytes_ = 512, .max_output_bytes_ = 4096 });
  return plain == input ? 0 : 1;
}
```

## Layout

Each token encodes a literal length in the high nibble and a match
length minus four in the low nibble. For either nibble equal to 15,
add successive unsigned bytes through the first byte below 255. This
includes a terminating zero for an exact 15 or 15 + 255 × k. The literal
extension comes directly after the token, followed by literal bytes.
If input remains, read a little-endian 16-bit offset and then the match
extension. Copy forward from 1–65535 bytes behind the current output,
allowing overlap. The public decoder starts with no history. The internal
decoder may read the last 65535 bytes of a preceding dictionary, including
matches that continue into the current block.

The last sequence ends after the literals. Its low nibble is ignored
and the encoder writes zero there. A block with a match must have at
least five final literals and the last match must start at least twelve
decoded bytes before the end. Independent inputs shorter than thirteen
bytes use a single literal sequence. Empty plaintext encodes as `00`.
For example, `13 41 01 00 50 41 41 41 41 41` decodes to thirteen A bytes
from one literal, a seven-byte match at offset one and five more literals.

## Limits and failures

The optional second argument of `compress_block` caps plaintext at
16 MiB by default. Decoder `block_decode_options` defaults are 32 MiB for
`max_input_bytes_` and 16 MiB for `max_output_bytes_`. Both entry points
check the input cap first (`capacity_exceeded`). The decoder checks lengths
against remaining output as it reads them (`output_limit_exceeded`),
before copying or allocating. Missing tokens, extensions, literal bytes
or partial offsets give `truncated_input`. Zero or unavailable offsets
and invalid final literal counts or match positions give `invalid_payload`.
Impossible vector sizes give `numeric_overflow`. Allocation failures
propagate. A failed operation publishes no output.

## Cost

For N plaintext bytes and P wire bytes, compression takes O(N) time.
The encoder hashes four bytes at each search position and tries the
latest position in the slot, verifying the actual bytes. A failed
candidate costs at most four comparisons. A successful one advances
by the match length. The encoder reserves N + floor(N/255) + 2 bytes
for the result. Each match saves at least one byte after the token,
offset and extensions, covering a possible extra literal extension.
The sole scratch allocation is H × sizeof(size_t) for candidate positions.
H is zero for N up to twelve, otherwise the smallest power of two at
least min(N, 65536).

Decoding takes O(P + N) time. A first pass validates and measures the
block before the second fills an N-byte result. It never reserves the
ceiling. Both operations borrow caller input directly, keep constant
stack state and use no other staging or model. The dictionary, if any,
is also borrowed. Heap counts exclude allocator overhead and any extra
vector capacity.

The [fixture instructions](../test/fixtures/lz4/README.md) describe
offline checks and live comparisons with liblz4.
