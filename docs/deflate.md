# Raw DEFLATE

`<dacoexec/deflate.hpp>` writes a single [RFC 1951](https://www.rfc-editor.org/rfc/rfc1951.html)
stream. There is no file signature, wrapper or checksum. Preset dictionaries
and concatenated streams are unsupported. For integrity checks, verify the
decoded data separately.

## Encoding

`dacoexec::deflate::compress(source, options)` returns a byte vector.
`compress_stream(source, destination, options)` writes incrementally to a
byte output iterator, ostream or sink with `write(std::span<std::byte const>)`.
Both accept a single-pass source of bytes and optional `stream_options`.
The encoder checks `block_size_` before reading or writing and throws
`invalid_argument` outside 1–65535. The default is 65535 source bytes.

The encoder holds a full block until it sees another byte or reaches EOF.
This sets BFINAL on the last block even at exact size boundaries. Empty
input produces a single fixed block with bytes `03 00`. Each block uses the
greedy [LZ77 matcher](lz77.md) with up to 32768 preceding plaintext bytes,
including bytes from stored blocks. Matches stop at block boundaries.

The encoder compares three bit costs at the current offset.

- Stored blocks use three header bits, zero padding to the next byte,
  16 bits each for LEN and its complement, and eight bits per input byte.
- Fixed blocks use three header bits, canonical codes and extra bits for
  all tokens, and the end-of-block symbol 256. Length 258 uses symbol 285.
- Dynamic blocks use the same token sequence as fixed blocks. Their cost
  includes the three block header bits, HLIT, HDIST, HCLEN, the code-length
  tree, the run-length encoded widths, the token bits and symbol 256.

The smallest cost wins. Ties favor fixed, then stored, then dynamic. The
decision is local to each block. For both Huffman formats only a final
block pays for zero padding to a byte boundary. Otherwise the next header
starts immediately. The encoder writes ordinary fields least-significant
bit first and Huffman codes most-significant code bit first.

### Dynamic trees

The encoder counts each literal, length and distance symbol and one
end-of-block symbol. Binary package-merge bounds data codes to 15 bits
and code-length codes to seven. Equal weights sort by the lowest symbol
index in each item. A leaf precedes a package on an exact tie. A singleton
data symbol gets a one-bit code. With no matches the header transmits one
distance width of zero. A singleton code-length tree receives a dummy
symbol among the first four mandatory positions.

Trailing unused widths are trimmed to the RFC minima of 257 literal/length
entries, one distance entry and four code-length entries. Literal/length
and distance widths form one sequence. The writer takes up to 138 zeros
with symbol 18 for runs of at least 11, then uses 17 for 3–10 zeros. Nonzero
runs start with a literal and use 16 for 3–6 additional copies at a time.
One or two leftover widths are emitted literally.

## Decoding and statistics

Include `<dacoexec/deflate_decoder.hpp>` for `dacoexec::deflate::decoder`
and `decoder_revision == 1`. Call `reset({.max_output_bytes_ = limit})`,
then use the [step loop](rle.md) with disjoint input and output spans.
The decoder owns the fixed workspace. Work units cover fields, Huffman
bits, alphabet construction, a token of up to 258 bytes or a bounded copy.
Resubmit the exact remaining suffix after a yield or output stall. Keep
the final signal set until done. Only a terminal `done` proves EOF.

The default limit is `UINT64_MAX`. Each stored block, literal or match
is reserved before expansion. Results distinguish `output_limit_exceeded`,
`truncated_input` and `invalid_payload`. Unused bits in the last byte
are ignored. Extra bytes and extension 31 on length symbol 284 are rejected.
A failed step can still carry output. Accept the prefix once and use
`progress()` to inspect input, logical bits, reserved, decoded and delivered
bytes and the number of blocks, including empty ones. Raw DEFLATE lacks
integrity checks, so `verified_bytes_` remains zero.

## Memory

For block size B and window W = 32768, the streaming encoder uses B staged
bytes, up to W history bytes, one byte of lookahead, and up to B LZ77 tokens.
The matcher adds at most W `size_t` links and W map nodes keyed by three-byte
prefixes. Thus the main allocations total at most
`B + W + B * sizeof(token) + W * (sizeof(size_t) + node_size)` bytes of
element storage, excluding allocator and container overhead. The encoder
counts bits without allocating candidate output streams.

Dynamic coding adds at most three Huffman tables and 316 width runs.
Package-merge builds one alphabet at a time. For N active symbols, at most
286, each of at most 15 levels holds fewer than 2N items. Including the
original leaves and temporary pairs gives an upper bound of
`32 * N * sizeof(package_item)` bytes of item storage. Width and frequency
arrays, the bit accumulator and shared fixed tables have constant bounds.
Tiny block sizes can increase work because the matcher indexes history
afresh for each block.

The decoder contains a 32 KiB history window, a 258-byte pending token,
three bounded dynamic tables and fixed width arrays. It never allocates.
The fixed trees are shared. Source and destination buffers belong to the
caller. The encoder view additionally retains one encoded block, bounded
by B + 6 bytes including the partial byte from the previous block.

## CLI and interoperability

```sh
dacoexec compress --algorithm deflate --block-size 32768 input.bin stream.raw
dacoexec decompress --format deflate --max-output-size 1048576 stream.raw output.bin
```

Raw mode requires explicit selection. The CLI publishes output only on
success. Python zlib uses `wbits=-15` for raw streams. The
[interoperability test](../test/interop/deflate.py) checks decoded bytes in
both directions and verifies exact end-of-stream with `decompressobj(-15)`.
