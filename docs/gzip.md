# gzip streams

`<dacoexec/gzip.hpp>` implements [RFC 1952](https://www.rfc-editor.org/rfc/rfc1952.html)
members with [DEFLATE](deflate.md) payloads. The library needs no external
compression library.

```cpp
#include <dacoexec/gzip.hpp>
#include <sstream>
#include <string_view>

int main()
{
  namespace codec = dacoexec::gzip;
  constexpr std::string_view input = "Wikipedia";
  auto wire = codec::compress(input, {.block_size_ = 3});
  std::ostringstream output;
  auto stats = codec::decompress_stream(wire, output, {.max_output_bytes_ = input.size()});
  return output.str() == input && stats.members_ == 1 ? 0 : 1;
}
```

## API and publication

`compress` and `decompress` accept a single-pass byte range and return a
complete byte vector on success. `compress_stream` and `decompress_stream`
take an additional destination after the source. Use a byte output iterator,
an ostream or a sink with `void write(std::span<std::byte const>)`.
Options are optional final arguments.

- `stream_options::block_size_` is the maximum plaintext bytes per block,
  1 through 65535, default 65535. Other values raise `invalid_argument`
  before reading input or writing the header.
- `decode_options::max_output_bytes_` limits total plaintext across members.
  Its default is `UINT64_MAX`. Zero permits only empty output. A stored
  block, match or literal exceeding the remaining allowance raises
  `output_limit_exceeded` before any part of that operation reaches the sink.
- Both streaming calls return `stream_statistics`. The 64-bit
  `input_bytes_` and `output_bytes_` include all headers and trailers on the
  compressed side. `members_` counts members, including empty ones.
  Counter overflow, including the DEFLATE bit position, raises `numeric_overflow`.

A failed streaming call can leave a prefix in the destination. The decoder
flushes each member’s plaintext **before** checking its trailer. Use the
vector API or stage output if publication depends on successful validation.
Client and allocation exceptions propagate unchanged.

## Wire layout and errors

A stream consists of one or more adjacent gzip members. The encoder writes
exactly one member even for empty input. Each member starts with fresh
DEFLATE history, CRC32 and size counters. Multibyte integers are little-endian.

1. The writer emits `1f 8b 08 00 00 00 00 00 00 ff`. Method 8 means
   DEFLATE. FLG, MTIME and XFL are zero and OS is 255. An incorrect
   initial signature or any reserved FLG bit raises `invalid_archive`.
   Other compression methods raise `unsupported_coder`.
2. The reader accepts FTEXT and arbitrary MTIME, XFL and OS. For FEXTRA
   it reads a 16-bit XLEN and skips exactly that many opaque bytes.
   FNAME and FCOMMENT each end with a zero byte. Strings are discarded
   incrementally and never used as paths. FHCRC must equal the low
   16 bits of IEEE CRC32 over all preceding header bytes, including
   terminators and XLEN. Failure raises `checksum_mismatch`.
3. Stored, fixed and dynamic DEFLATE blocks use low-bit-first fields
   and most-significant-code-bit-first Huffman words. A distance must
   fit the member's available history up to 32768 bytes. Invalid blocks
   raise `invalid_payload`. The trailer starts at the next byte boundary.
4. The trailer contains the IEEE CRC32 of the plaintext followed by
   ISIZE, the plaintext length modulo 2^32. Each field takes four bytes.
   A complete trailer with a wrong checksum raises `checksum_mismatch`.
   A wrong size raises `invalid_payload`. An empty member has payload
   `03 00` and an all-zero trailer.
5. The reader requires EOF or another member. A non-member suffix
   (including zero padding) raises `invalid_payload` for a bad signature.
   A short field, including a partial signature, missing string terminator
   or incomplete trailer, raises `truncated_input`. Empty wire input is
   also truncated.

## Cost

Let N be plaintext bytes, C wire bytes, K blocks, B the configured block
size and W = 32768. Encoding takes
`O((N + K W) log W + N × 64 × 258 + K)` time with fixed alphabets.
The matcher reindexes history per block and inspects at most 64 candidate
matches of up to 258 bytes per position. Decoding takes `O(C + N)` time.
The checksum adds one linear pass over staged chunks in either direction.

Peak workspace follows the [DEFLATE bounds](deflate.md#memory).
Encoding stages B input bytes and up to W history bytes, one byte of
lookahead, at most B tokens, W links and W map nodes. Dynamic coding adds
up to 316 width runs, three Huffman tables and up to
`32 × 286 × sizeof(package_item)` bytes of package scratch. Candidate
streams are counted without staging their bytes. The decoder uses a
32768-byte history, 4096 bytes of
pending output, 258 bytes for a token, two dynamic trees, 337 unsigned
widths and bounded header scratch. Framing adds only fixed stack state,
including a rolling 32-bit CRC and two four-byte trailer fields.
Consecutive members reuse the same workspace bound. These bounds exclude
allocator overhead, caller buffers and vector results.

## CLI and verification

```sh
dacoexec compress --algorithm gzip --block-size 32768 input.bin stream.gz
dacoexec decompress --format gzip --max-output-size 1048576 stream.gz output.bin
```

The two sizes use bytes and the same defaults and limits as the API.
`--table-log` is incompatible. The CLI only publishes its temporary file on
success, including when `--force` permits replacing an existing destination.
Default decompression recognizes native archives only.
See the [offline fixture](../test/fixtures/gzip/) and
[Python interoperability checks](../test/interop/gzip_stream.py).
