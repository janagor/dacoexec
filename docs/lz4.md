# LZ4 frames and blocks

## Framed streams

`dacoexec::lz4::compress` writes one standard [LZ4 frame](https://github.com/lz4/lz4/blob/ebb370ca83af193212df4dcbadcc5d87bc0de2f0/doc/lz4_Frame_format.md).
`decompress` reads a whole sequence and returns its combined plaintext.
Pass a byte range to either operation. The corresponding `compress_stream`
and `decompress_stream` take a destination after the source, accepting a
byte output iterator, ostream or sink with `write(std::span<std::byte const>)`.
They report checked 64-bit `input_bytes_`, `output_bytes_` and `blocks_`.
Counts include wire overhead and skipped bytes. Each data block counts
once, even an empty one. Frame headers, skips and end marks do not count
as blocks.

The CLI uses `compress --algorithm lz4` and `decompress --format lz4`.
`--block-size` and `stream_options::block_size_` specify the maximum
plaintext bytes per block, one of 65536 (default), 262144, 1048576 or
4194304. `--max-output-size` and `decode_options::max_output_bytes_`
limit cumulative plaintext, defaulting to UINT64_MAX. Zero permits only
empty output. Invalid block sizes fail with `invalid_argument` before I/O.

### Wire format

Multibyte fields are little-endian. All hashes use
[XXH32](https://github.com/Cyan4973/xxHash/blob/dev/doc/xxhash_spec.md)
with seed zero. A data frame begins with `04 22 4d 18`. FLG bits 7–6
select version 01. From bit 5 down, FLG selects independent blocks,
block checksums, an eight-byte content size, a content checksum, a
reserved zero bit and a dictionary ID. Dictionary IDs are unsupported.
BD bits 6–4 select block size IDs 4 through 7 in ascending order.
The other BD bits must be zero. After FLG, BD and any size field, the
header checksum holds bits 8–15 of the descriptor hash, excluding magic.

Each 32-bit block field stores its wire length in bits 0–30. Bit 31
selects uncompressed storage. Both wire and decoded lengths must fit
the BD maximum. The optional block checksum covers only the wire payload.
A zero word ends the frame. The word `80000000` instead denotes an empty
stored block and still requires its block checksum when enabled.
The optional final checksum hashes all plaintext in frame order.

The writer uses FLG `64`, independent blocks and a content checksum.
It stores the plaintext on ties or expansion. Empty input yields a frame
with zero blocks. The reader also accepts linked blocks, retaining up to
65535 preceding plaintext bytes across stored and compressed blocks.
Each frame starts with empty history. Skippable magic values from
`184d2a50` to `184d2a5f` precede a 32-bit length and that many ignored
bytes, consumed incrementally. A stream must contain at least one data
frame and reach EOF at a frame boundary.

### Failures and publication

A bad initial magic, version or reserved field gives `invalid_archive`.
Dictionary IDs give `unsupported_coder`. Missing data frames or incomplete
fields give `truncated_input`. Bad lengths, bad content size, malformed
matches and unknown trailing magic give `invalid_payload`. Checksum failures
give `checksum_mismatch`. Declared content size and decoded output are
checked against the remaining cap (`output_limit_exceeded`). Counter overflow
gives `numeric_overflow`. The decoder verifies any block checksum before
decoding and publishes only complete blocks. A final size mismatch,
bad content checksum or later frame error can follow published output.
Client exceptions propagate. The vector APIs return no result on failure.
The CLI publishes a temporary file only after success.

### Cost

With P wire and N plaintext bytes, time is O(P + N). For a block maximum
B the streaming encoder requests at most B bytes for staging, another
B + floor(B/255) + 2 bytes for its candidate and up to 65536 × sizeof(size_t)
bytes for the hash table. The decoder stages at most B wire bytes and B
decoded bytes. Stored blocks reuse their wire storage. Linked frames
add a history vector with capacity 2 × 65535 bytes to amortize compaction.
Skipped data needs no heap. Descriptor, rolling hash and other scratch
use constant stack space. These bounds exclude caller input, destination
storage (including growing result vectors), allocator overhead and any
extra vector capacity.

## Raw LZ4 blocks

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
  auto frame = dacoexec::lz4::compress(input, { .block_size_ = 65536 });
  auto restored = dacoexec::lz4::decompress(frame, { .max_output_bytes_ = 300 });
  return plain == input && restored == input ? 0 : 1;
}
```

### Layout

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

### Limits and failures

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

### Cost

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
