# zlib streams

`<dacoexec/zlib.hpp>` implements one [RFC 1950](https://www.rfc-editor.org/rfc/rfc1950.html)
stream with a [DEFLATE](deflate.md) payload. The library has no dependency
on a system zlib installation.

```cpp
#include <dacoexec/zlib.hpp>
#include <dacoexec/zlib_decoder.hpp>
#include <array>
#include <string_view>

int main()
{
  namespace codec = dacoexec::zlib;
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
six framing bytes on the compressed side and include empty blocks.

Include `<dacoexec/zlib_decoder.hpp>` alone for exception-disabled decoding.
Use the [step protocol](deflate.md) with `zlib::limits::max_output_bytes_`
to limit total plaintext across blocks. Its default is `UINT64_MAX`. Zero
permits only empty plaintext. The decoder rejects a stored block, match or
literal exceeding the remaining allowance with `output_limit_exceeded`
before delivering any part of that operation.

`progress().input_bytes_` includes all framing bytes taken so far.
`delivered_bytes_` counts bytes written to output spans. They remain
provisional until both the trailer and EOF pass. At that point
`verified_bytes_` advances to the full length. Stage output separately
when publication depends on successful validation. Failures are returned
by value with the offending field start or first missing bit when known.

## Wire layout and errors

1. CMF and FLG are two bytes. The deterministic writer uses `78 9c` for
   method 8, CINFO 7 (32768 bytes), FLEVEL 2 and no dictionary. The reader
   checks that the big-endian header is divisible by 31 and CINFO is 0–7
   (`invalid_archive`). Other methods and FDICT return `unsupported_coder`
   before reading any dictionary ID. All four FLEVEL hints are accepted.
2. Stored, fixed and dynamic blocks follow RFC 1951, with low-bit-first
   fields and most-significant-code-bit-first Huffman words. A distance
   must fit both the available history and the advertised window of
   `2^(CINFO + 8)` bytes. Violations and malformed blocks return
   `invalid_payload`. The reader skips unused bits after the final block
   and continues at the next byte on the same input cursor.
3. The four-byte big-endian Adler-32 covers all plaintext. Start with
   A = 1 and B = 0. For each unsigned byte x, add x to A and then add
   the updated A to B, reducing each sum modulo 65521. Store B in the high
   half and A in the low half. `Wikipedia` gives `11 e6 03 98`. A mismatch
   returns `checksum_mismatch`. The reader then requires EOF. Suffixes,
   including a second stream, return `invalid_payload`.

A short field anywhere returns `truncated_input`. Empty plaintext encodes
as `78 9c 03 00 00 00 00 01`.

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
32768-byte history even for smaller advertised windows, 258 bytes for a token, two dynamic trees, 337 unsigned
widths and bounded header scratch. Framing adds only fixed stack state,
including two 32-bit sums and a four-byte trailer. These bounds exclude
allocator overhead, caller buffers and vector results.

## CLI and verification

```sh
dacoexec compress --algorithm zlib --block-size 32768 input.bin stream.z
dacoexec decompress --format zlib --max-output-size 1048576 stream.z output.bin
```

The two sizes use bytes and the same defaults and limits as the API.
`--table-log` is incompatible. The CLI only publishes its temporary file on
success, including when `--force` permits replacing an existing destination.
Default decompression recognizes native archives only.
See the [offline fixture](../test/fixtures/zlib/) and
[Python interoperability checks](../test/interop/zlib_stream.py).
