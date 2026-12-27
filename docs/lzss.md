# DSS1 LZSS archives

DSS1 is a project-specific LZSS format. The CLI writes it with
`--algorithm lzss` and recognizes the magic during decompression.

```sh
dacoexec compress --algorithm lzss --block-size 65536 input.bin output.dss
dacoexec decompress --max-output-size 1048576 output.dss restored.bin
```

Use [native encoding](encoding.md) with `lzss::encode` and
`lzss::encode_options` from `<dacoexec/lzss/encoder.hpp>`. The reader is
`lzss::decoder` in `<dacoexec/lzss/decoder.hpp>`. See the
[strict incremental protocol](strict-decoding.md). A frame is verified
before publication. Earlier frames survive a later failure.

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
Both accept 1 byte through 16 MiB. Invalid options return
`invalid_argument`. N and P must each be positive and at most 16 MiB.
The decoder checks both against `max_frame_size_` before reading a body
and checks N against the remaining `max_output_bytes_` before expansion.
The latter defaults to UINT64_MAX. Zero allows only empty archives.
See the [native errors](archive-formats.md) for header, truncation,
checksum, limit and EOF failures. Any malformed group inside a complete
payload returns `invalid_payload`.

## Cost

Let B be the block size, H = min(N, 4096), and M the implementation's
bytes per ordered map node. The greedy matcher checks up to 64 newest
three-byte prefix hits, prefers the nearest longest match and indexes
skipped positions. Encoding costs O(N log(H+1) + N × 64 × 18) time.
Peak live storage is B + (N − 1) + H × (sizeof(size_t) + M) + O(1)
bytes for staged input, one candidate, predecessor slots and prefix nodes.
No token list is retained. Decoding takes O(P + N) time. These figures
exclude caller buffers, vector spare capacity and allocator overhead.

[Independent fixtures](../test/fixtures/lzss/README.md) include a cross-frame
reference that must fail after the first frame has been written.

## DSS1 reader

The reader shares the D771 grouped decoder and uses DSS1 polarity,
a two-byte match and a 4096-byte window. It stores a partial group and
match in fixed space. Supply at least `max_frame_size_` bytes of scratch
and choose that limit to accommodate both N and P, up to 16 MiB.
For example, the compressed body `01 5a` reconstructs one Z, so it
requires a frame limit of at least two bytes even though N is one.
The reader uses plaintext already in scratch for history.

One token-body work unit consumes one byte and reconstructs at most
18 bytes. Invalid distance, excessive length and unused flags are
reported separately. Independent vectors cover a cross-frame reference,
padding and a RAW tie.

## DSS1 writer

The native callback writer replaces both stream and vector encoders.
The D771 bounded group builder can serialize DSS1 tokens with the
opposite flag polarity and one packed word per match. Candidate storage
shrinks to N − 1 bytes, removing the extra flags reservation and its
overflow path. The greedy matcher still uses the 4096-byte window.
Callback errors and byte limits are checked before reporting success.
The exact tie and repeat fixtures exercise the RAW decision and packed
layout, including the distance and length biases.
