# Raw DEFLATE

`<dacoexec/deflate.hpp>` reads and writes a single [RFC 1951](https://www.rfc-editor.org/rfc/rfc1951.html)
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

The encoder compares the two costs at the current bit offset.

- Stored blocks use three header bits, zero padding to the next byte,
  16 bits each for LEN and its complement, and eight bits per input byte.
- Fixed blocks use three header bits, canonical codes and extra bits for
  all tokens, and the end-of-block symbol 256. Length 258 uses symbol 285.
  Only the final block includes zero padding to a byte boundary.

The cheaper representation wins, with fixed winning ties. The decision
is local to each block. A fixed block can end in the middle of a byte and
the next header starts immediately. The encoder writes ordinary fields
least-significant bit first and Huffman codes most-significant code bit first.

## Decoding and statistics

`decompress` and `decompress_stream` also accept dynamic Huffman blocks.
Use `decode_options{.max_output_bytes_ = limit}` to cap total plaintext
before each stored block, literal or match. The default is `UINT64_MAX`.
The decoder rejects excess output with `output_limit_exceeded`, short input
with `truncated_input`, and malformed data or trailing bytes with
`invalid_payload`. Unused bits in the last byte are ignored.

Both streaming functions return `stream_statistics` with `input_bytes_`,
`output_bytes_` and `blocks_`. Counts include empty blocks and the final
partially used byte. A failing stream can leave a prefix in the destination.
The vector functions return the complete result on success.

## Memory

For block size B and window W = 32768, the streaming encoder uses B staged
bytes, up to W history bytes, one byte of lookahead, and up to B LZ77 tokens.
The matcher adds at most W `size_t` links and W map nodes keyed by three-byte
prefixes. Thus the main allocations total at most
`B + W + B * sizeof(token) + W * (sizeof(size_t) + node_size)` bytes of
element storage, excluding allocator and container overhead. The encoder
counts bits without allocating candidate output streams. Counters, the bit
accumulator and shared fixed tables have constant size. Tiny block sizes
can increase work because the matcher indexes history afresh for each block.

The streaming decoder uses a 32 KiB window, 4 KiB of staged output, up to
two dynamic trees, 337 unsigned widths and constant-size state. Caller
storage, stream buffers and vector results are additional in both directions.

## CLI and interoperability

```sh
dacoexec compress --algorithm deflate --block-size 32768 input.bin stream.raw
dacoexec decompress --format deflate --max-output-size 1048576 stream.raw output.bin
```

Raw mode requires explicit selection. The CLI publishes output only on
success. Python zlib uses `wbits=-15` for raw streams. The
[interoperability test](../test/interop/deflate.py) checks decoded bytes in
both directions and verifies exact end-of-stream with `decompressobj(-15)`.
