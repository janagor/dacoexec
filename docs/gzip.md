# gzip streams

`<dacoexec/gzip.hpp>` implements [RFC 1952](https://www.rfc-editor.org/rfc/rfc1952.html)
members with [DEFLATE](deflate.md) payloads. The library needs no external
compression library.

```cpp
#include <dacoexec/gzip.hpp>
#include <dacoexec/gzip_decoder.hpp>
#include <array>
#include <string_view>

int main()
{
  namespace codec = dacoexec::gzip;
  constexpr std::string_view input = "Wikipedia";
  auto wire = codec::compress(input, {.block_size_ = 3});
  std::array<std::byte, input.size()> output{};
  codec::decoder decoder;
  if (!decoder.reset({.max_output_bytes_ = output.size()}).has_value()) { return 1; }
  auto step = decoder.step(wire, true, output, 1024);
  return step.has_value() && *step.value_if() == dacoexec::step_status::done
         && decoder.progress().verified_bytes_ == input.size() ? 0 : 1;
}
```

## API and publication

`compress` accepts a single-pass byte range and returns a byte vector.
`compress_stream` takes an additional destination after the source. Use a
byte output iterator, an ostream or a sink with
`void write(std::span<std::byte const>)`. Both accept `stream_options`
with `block_size_` from 1 through 65535 (default 65535). Other values raise
`invalid_argument` before I/O. The returned `stream_statistics` count all
framing bytes on the compressed side and include empty members.

Include `<dacoexec/gzip_decoder.hpp>` alone for exception-disabled decoding.
Use the [step protocol](deflate.md) with `gzip::limits::max_output_bytes_`
to limit total plaintext across members. Its default is `UINT64_MAX`. Zero
permits only empty plaintext. The decoder rejects a stored block, match or
literal exceeding the remaining allowance with `output_limit_exceeded`
before delivering any part of that operation.

`progress().input_bytes_` includes all framing bytes taken so far.
`delivered_bytes_` counts bytes written to output spans. The current
member remains provisional until both CRC32 and ISIZE pass. At that
point `members_` increments and `verified_bytes_` advances to the end
of the member. A later failure preserves this verified prefix. Stage
output separately when publication depends on successful validation of
the entire stream. Failures are returned by value with the offending
field start or first missing bit when known.

## Wire layout and errors

A stream consists of one or more adjacent gzip members. The encoder writes
exactly one member even for empty input. Each member starts with fresh
DEFLATE history, CRC32 and size counters. Multibyte integers are little-endian.

1. The writer emits `1f 8b 08 00 00 00 00 00 00 ff`. Method 8 means
   DEFLATE. FLG, MTIME and XFL are zero and OS is 255. An incorrect
   initial signature or any reserved FLG bit returns `invalid_archive`.
   Other compression methods return `unsupported_coder`.
2. The reader accepts FTEXT and arbitrary MTIME, XFL and OS. For FEXTRA
   it reads a 16-bit XLEN and skips exactly that many opaque bytes.
   FNAME and FCOMMENT each end with a zero byte. Strings are discarded
   incrementally and never used as paths. FHCRC must equal the low
   16 bits of IEEE CRC32 over all preceding header bytes, including
   terminators and XLEN. Failure returns `checksum_mismatch`.
3. Stored, fixed and dynamic DEFLATE blocks use low-bit-first fields
   and most-significant-code-bit-first Huffman words. A distance must
   fit the member's available history up to 32768 bytes. Invalid blocks
   return `invalid_payload`. The trailer starts at the next byte boundary.
4. The trailer contains the IEEE CRC32 of the plaintext followed by
   ISIZE, the plaintext length modulo 2^32. Each field takes four bytes.
   A complete trailer with a wrong checksum returns `checksum_mismatch`.
   A wrong size returns `invalid_payload`. An empty member has payload
   `03 00` and an all-zero trailer.
5. The reader requires EOF or another member. A non-member suffix
   (including zero padding) returns `invalid_payload` for a bad signature.
   A short field, including a partial signature, missing string terminator
   or incomplete trailer, returns `truncated_input`. Empty wire input is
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
streams are counted without staging their bytes. The decoder owns a
32768-byte history, a 258-byte pending token, three bounded dynamic
tables and fixed width arrays. Framing adds fixed state,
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
