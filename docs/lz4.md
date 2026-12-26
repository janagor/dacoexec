# LZ4 frames and blocks

## Framed streams

`dacoexec::lz4::encode` writes one standard [LZ4 frame](https://github.com/lz4/lz4/blob/ebb370ca83af193212df4dcbadcc5d87bc0de2f0/doc/lz4_Frame_format.md).
Use the [native encoding callbacks](encoding.md). A complete frame
counts once in `frames_`. Each accepted data block increments
`blocks_`. Input and output limits apply to the entire stream.
For decoding include `<dacoexec/lz4_decoder.hpp>` and use
`dacoexec::lz4::decoder` with the [incremental protocol](strict-decoding.md).
The decoder accepts a sequence of frames. Read `input_bytes_`,
`delivered_bytes_`, `blocks_` and `frames_` from its progress snapshot.
Counts include wire overhead and skipped bytes. Each data block counts
once, even an empty one. Frame headers, skips and end marks do not count
as blocks.

The CLI uses `compress --algorithm lz4` and `decompress --format lz4`.
`--block-size` and `encode_options::block_size_` specify the maximum
plaintext bytes per block, one of 65536 (default), 262144, 1048576 or
4194304. `--max-output-size` and `limits::max_output_bytes_`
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
gives `numeric_overflow`. The decoder checks wire bytes as it parses them.
A malformed sequence can therefore fail before its wire checksum.
The decoder withholds each block until its optional block checksum passes. A final size mismatch,
bad content checksum or later frame error can follow published output.
The contiguous verified prefix advances after a block checksum or a
complete frame content checksum. It cannot cross unchecked plaintext.
One work unit handles a field or transition, or at most 4096 bytes of
payload, history, hashing, skipping or output. Missing fields name the
EOF position. Invalid lengths point to their token or field, invalid
offsets to the low offset byte and checksum failures to the checksum.
The CLI publishes a temporary file only after success.

### Cost

With P wire and N plaintext bytes, time is O(P + N). For a block maximum
B the streaming encoder requests at most B bytes for staging, another
B + floor(B/255) + 2 bytes for its candidate and up to 65536 × sizeof(size_t)
bytes for the hash table. The decoder needs caller workspace of
`decoder::workspace_size(limits)` bytes, equal to `limits.max_block_size_`
plus 65535 bytes of linked history. The default allows every standard
BD value. A configured workspace bound outside 1 through 4194304 is
invalid. A larger declared BD value or short workspace fails with
`capacity_exceeded`. The counters, rolling hashes and partial fields
occupy fixed state. Decoding allocates no heap storage.

## Raw LZ4 blocks

The caller supplies the exact extent of one independent
[LZ4 block](https://github.com/lz4/lz4/blob/ebb370ca83af193212df4dcbadcc5d87bc0de2f0/doc/lz4_Block_format.md)
and an output ceiling. Read the actual length from decoder progress.
There is no header, checksum, end marker, frame or CLI selector.
A different extent can describe another valid block, so the surrounding
protocol must supply the boundary and any integrity checks.

```cpp
#include <dacoexec/lz4.hpp>
#include <algorithm>
#include <span>
#include <vector>

int main()
{
  std::vector<std::byte> input(300, std::byte{'A'});
  auto read = [&](std::span<std::byte> page) -> dacoexec::read_result {
    std::ranges::copy(input, page.begin());
    return { .count_ = input.size(), .final_ = true };
  };
  std::vector<std::byte> wire;
  auto write = [&](std::span<std::byte const> bytes) -> dacoexec::write_result {
    wire.insert(wire.end(), bytes.begin(), bytes.end());
    return { .accepted_ = bytes.size() };
  };
  auto const encoded = dacoexec::lz4::encode_block(read, write);
  if (!encoded.has_value() || encoded.value_if()->status_ != dacoexec::encode_status::complete) {
    return 1;
  }
  dacoexec::lz4::block_decoder decoder;
  dacoexec::lz4::block_limits limits{ .max_input_bytes_ = 512, .max_output_bytes_ = 300 };
  std::vector<std::byte> scratch(decoder.workspace_size(limits)), plain(300);
  if (!decoder.reset(limits, scratch).has_value()) { return 1; }
  auto const done = decoder.step(wire, true, plain, 64);
  return done.has_value() && *done.value_if() == dacoexec::step_status::done
         && plain == input ? 0 : 1;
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

`encode_block` accepts `block_encode_options`. The input limit defaults to
16 MiB. Both input and output limits use the native callback contract. Decoder `block_limits` defaults are 32 MiB for
`max_input_bytes_` and 16 MiB for `max_output_bytes_`. Workspace is the smaller of the output
cap and `max_block_size_` (16 MiB by default). Increase both limits to
accept larger blocks. An excess wire byte gives `capacity_exceeded`. The decoder checks lengths
against remaining output as it reads them (`output_limit_exceeded`),
before copying or allocating. Missing tokens, extensions, literal bytes
or partial offsets give `truncated_input`. Zero or unavailable offsets
and invalid final literal counts or match positions give `invalid_payload`.
Impossible span sizes give `numeric_overflow`. Results stay in scratch
until a structurally valid EOF. Raw data has no verified prefix.

### Cost

For N plaintext bytes and P wire bytes, compression takes O(N) time.
The encoder hashes four bytes at each search position and tries the
latest position in the slot, verifying the actual bytes. A failed
candidate costs at most four comparisons. A successful one advances
by the match length. The encoder reserves N + floor(N/255) + 2 bytes
for the result. Each match saves at least one byte after the token,
offset and extensions, covering a possible extra literal extension.
The callback driver stages N input bytes. Candidate positions use
H × sizeof(size_t) bytes, excluding vector spare capacity.
H is zero for N up to twelve, otherwise the smallest power of two at
least min(N, 65536).

Decoding takes O(P + N) time in a single pass, using the supplied
workspace as history with constant additional state.

The [fixture instructions](../test/fixtures/lz4/README.md) describe
offline checks and live comparisons with liblz4.
