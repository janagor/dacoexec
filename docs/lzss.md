# DSS1 LZSS archives

DSS1 is a project-specific LZSS format. The CLI writes it with
`--algorithm lzss` and recognizes the magic during decompression.

```sh
dacoexec compress --algorithm lzss --block-size 65536 input.bin output.dss
dacoexec decompress --max-output-size 1048576 output.dss restored.bin
```

```cpp
#include <dacoexec/lzss.hpp>
#include <string>

int main()
{
  std::string input = "AAAAAA";
  auto wire = dacoexec::lzss::compress(input);
  auto bytes = dacoexec::lzss::decompress(wire, { .max_output_bytes_ = input.size() });
  return bytes.size() == input.size() ? 0 : 1;
}
```

`compress_stream` and `decompress_stream` accept a byte range (including
single-pass ranges), a byte output iterator, ostream or sink with
`void write(std::span<std::byte const>)`, and optional settings.
Statistics count all input and output bytes including framing on the wire,
and data frames excluding END. The decoder publishes only verified frames.
Earlier frames survive a later failure. Client exceptions propagate.
Vector APIs materialize the complete result and return nothing on failure.

## Format

Use the [native envelope](archive-formats.md) with header
`44 53 53 31 00 00 00 00`. Every frame starts with empty history.
The 13-byte header holds a tag, plaintext size N, entire payload size P
and IEEE CRC32 over plaintext. All three integers are little-endian u32.
Tag 00 stores N bytes verbatim. Tag 01 stores token groups. Tag ff ends
the archive with all remaining fields zero and immediate EOF.

Each group starts with one flags byte, low bit first. For each of up to
eight tokens, a one selects a literal byte. A zero selects a little-endian
u16. The low 12 bits give distance minus one (distance 1–4096), and the
high four bits give length minus three (length 3–18). Copy one byte at a
time from that distance behind the current position. Already produced bytes
of this match can be reused. No match may start before this frame or
extend beyond N. Stop at N, require zero unused flag bits and consume
exactly P bytes.

For six copies of A the body is `01 41 00 20`, one literal followed by
a length-five copy at distance one. For four copies the candidate
`01 41 00 00` ties RAW, so the encoder emits RAW. The decoder accepts
expanded compressed bodies within its limits.

The block size defaults to 1 MiB and the decode frame cap to 16 MiB.
Both accept 1 through 16 MiB in bytes. Invalid options raise
`invalid_argument`. N and P must each be positive and at most 16 MiB.
The decoder checks both against `max_frame_size_` before staging a body
and checks N against the remaining `max_output_bytes_` before expansion.
The latter defaults to UINT64_MAX. Zero allows only empty archives.
See the [native errors](archive-formats.md) for header, truncation,
checksum, limit and EOF failures. Any malformed group inside a complete
payload raises `invalid_payload`.

## Cost

Let B be the block size, H = min(N, 4096), and M the implementation's
bytes per ordered map node. The greedy matcher checks up to 64 newest
three-byte prefix hits, prefers the nearest longest match and indexes
skipped positions. Encoding costs O(N log(H+1) + N × 64 × 18) time.
Peak live storage is B + N + ceil(N/8) + H × (sizeof(size_t) + M) + O(1)
bytes for staged input, one candidate, predecessor slots and prefix nodes.
No token list is retained. Decoding takes O(P + N) time and at most
P + N heap bytes for staged body and output plus a 4096-byte stack ring
and constant scratch. These figures exclude caller buffers, vector spare
capacity and allocator overhead. Vector APIs also retain the accumulating
result and may briefly hold both allocations during growth.

[Independent fixtures](../test/fixtures/lzss/README.md) include a cross-frame
reference that must fail after the first frame has been written.

## DSS1 reader migration

Replace the vector and range facades with the D771 grouped decoder
using DSS1 polarity, a two-byte match and a 4096-byte window. The
decoder stores the partial group and a match in fixed space. The caller
provides N bytes of frame scratch (at most 16 MiB) including the history.
The decoder will consume one body byte and reconstruct at most 18 bytes
per work unit. Invalid distance, excessive length and unused flags are
reported separately. Verify before publication and test the independent
cross-frame reference, padding and RAW tie cases.
