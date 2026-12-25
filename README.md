# dacoexec

Header-only C++20 Huffman, adaptive Huffman, ANS, arithmetic, run-length, LZ77, LZSS, raw LZF, LZ4, Snappy, LZ78, LZW, PPM, FSE, bzip2, gzip, zlib, raw DEFLATE and block-sorting compression
with move-to-front and Burrows–Wheeler byte transforms. The core
`dacoexec::dacoexec` CMake target has no third-party dependencies.

```cmake
find_package(dacoexec CONFIG REQUIRED)
add_executable(consumer main.cpp)
target_link_libraries(consumer PRIVATE dacoexec::dacoexec)
```

## Supported API

Only declarations documented in these facade headers are supported:

| Header | Interface |
| --- | --- |
| `<dacoexec/dacoexec.hpp>` | All dependency-free facades below |
| `<dacoexec/huffman.hpp>` | Huffman archive compression and decompression |
| `<dacoexec/adaptive_huffman.hpp>` | [DAH1 adaptive Huffman archives](docs/adaptive_huffman.md) |
| `<dacoexec/ans.hpp>` | ANS archive compression and decompression |
| `<dacoexec/arithmetic.hpp>` | Static/adaptive range and fixed/context binary arithmetic archives |
| `<dacoexec/rle.hpp>` | Run-length archive compression and decoder |
| `<dacoexec/rle_decoder.hpp>` | Incremental DRL1 decoder with caller storage |
| `<dacoexec/decoder.hpp>` | Step statuses and decoder progress |
| `<dacoexec/result.hpp>`, `<dacoexec/errc.hpp>` | [Results and diagnostics](docs/strict-decoding.md) |
| `<dacoexec/lz77.hpp>` | LZ77 archive compression and decompression |
| `<dacoexec/lzss.hpp>` | [DSS1 LZSS archives](docs/lzss.md) |
| `<dacoexec/lzf.hpp>` | [Raw LZF blocks with caller-supplied sizes](docs/lzf.md) |
| `<dacoexec/snappy.hpp>` | [Snappy framed streams and raw blocks](docs/snappy.md) |
| `<dacoexec/lz4.hpp>` | [LZ4 frames and raw blocks](docs/lz4.md) |
| `<dacoexec/lz78.hpp>` | LZ78 archive compression and decompression |
| `<dacoexec/lzw.hpp>` | LZW archive compression and decompression |
| `<dacoexec/bwt_rle.hpp>` | Block-sorting archive compression and decompression |
| `<dacoexec/context_range.hpp>` | [Order-one and order-two range archives](docs/context_range.md) |
| `<dacoexec/ppm3.hpp>` | [Order-three PPM-C and PPM-D archives](docs/ppm3.md) |
| `<dacoexec/ppm.hpp>` | Order-two PPM archive compression and decompression |
| `<dacoexec/fse.hpp>` | Finite State Entropy archive compression and decompression |
| `<dacoexec/deflate.hpp>` | Raw DEFLATE compression and decompression |
| `<dacoexec/bzip2.hpp>` | [BZh blocks and concatenated bzip2 members](docs/bzip2.md) |
| `<dacoexec/gzip.hpp>` | [RFC 1952 gzip members with CRC32](docs/gzip.md) |
| `<dacoexec/zlib.hpp>` | [RFC 1950 streams with Adler-32](docs/zlib.md) |
| `<dacoexec/mtf.hpp>` | Move-to-front block encoding and decoding |
| `<dacoexec/numeric.hpp>` | [Reversible differences, XOR, byte and bit shuffle](docs/numeric.md) |
| `<dacoexec/packing.hpp>` | [Fixed-width packing, frame of reference and Simple-8b](docs/packing.md) |
| `<dacoexec/timeseries.hpp>` | [Gorilla-style timestamp and value blocks](docs/timeseries.md) |
| `<dacoexec/integer.hpp>` | [VarInt, LEB128, ZigZag, Fibonacci, Elias omega and Exp-Golomb](docs/integer.md) |
| `<dacoexec/bwt.hpp>` | Burrows–Wheeler block transform and inverse |
| `<dacoexec/views.hpp>` | Archive, byte, block, bit, and integer adaptors |
| `<dacoexec/bit.hpp>` | MSB-first bit reader, writer, and output iterator |
| `<dacoexec/error.hpp>` | Archive, I/O, and codec exceptions |
| `<dacoexec/execution.hpp>` | Optional parallel compression and decompression with stdexec |

Everything under `dacoexec/detail/` is unsupported implementation, including
codec classes, trees, codebooks, frequency tables, probability models, block and
frame representations, serialization, integer primitives, node storage, and
generic sender machinery. These headers are installed so templates can compile;
installation does not make their declarations API. Old subsystem header paths
and low-level namespaces have been removed; there are no compatibility wrappers.

## Codecs

```cpp
#include <dacoexec/huffman.hpp>
#include <string>

std::string input = "hello hello hello";
auto compressed = dacoexec::huffman::compress(input);
auto restored = dacoexec::huffman::decompress(compressed); // vector<byte>
```

`ans::compress` / `ans::decompress` and `arithmetic::compress` /
`arithmetic::decompress` have the same interface. They read and
write complete archives, including empty archives, and estimate models
automatically. Custom ANS probability distributions are not currently public.
Huffman uses DHF1, adaptive Huffman uses DAH1, ANS uses DAN1, and arithmetic uses DAC1. Existing archive bytes and checksum validation
are preserved. Decompression requires the matching codec.

For repeated bytes use `dacoexec::rle::compress` and `dacoexec::rle::decoder`.
[DRL1](docs/rle.md) stores independent frames with a tag, original and stored
lengths, and CRC32. For example, four ASCII A bytes encode to the packet
`81 41` in hex. Frames use RAW whenever packets would tie or expand the input.
The default block is 1 MiB and the maximum is 16 MiB. DRL1 requires a
DRL1-aware reader. The decoder uses [span I/O](docs/rle.md) and returns
failures directly. Only the narrow decoder and protocol headers support
exception-disabled compilation. The DRL1 encode view is still available.

For repeated sequences use `dacoexec::lz77::compress` and
`dacoexec::lz77::decompress`. [D771](docs/lz77.md) resets its 32 KiB window
per frame and uses RAW on ties. Six ASCII A bytes encode to the body
`02 41 01 00 02` in hex. This sequential format requires a D771 reader
and uses the same block limits as DRL1.

For phrase dictionaries use `dacoexec::lz78::compress` and
`dacoexec::lz78::decompress`. [D781](docs/lz78.md) pairs a little-endian
16-bit prefix index with a suffix byte. The candidate for `ABA` is
`00 00 41 00 00 42 01 00` before RAW fallback. Each frame starts a fresh
dictionary, which resets after insertion 65535. D781 requires a matching
reader and uses the same block limits as DRL1.

For fixed-width LZW use `dacoexec::lzw::compress` and
`dacoexec::lzw::decompress`. [DLW1](docs/lzw.md) packs 12-bit codes MSB
first. The candidate for `AAA` is `04 11 00`, a tie that selects RAW.
Each frame starts with 256 literals and freezes at 4096 entries.
DLW1 uses the same block limits as DRL1 and requires a DLW1 reader.

For block sorting use `dacoexec::bwt_rle::compress` and
`dacoexec::bwt_rle::decompress`. [DBR1](docs/bwt_rle.md) stores a four-byte
primary row followed by RLE packets of move-to-front ranks from the BWT
last column. Nine ASCII A bytes give `00 00 00 00 00 41 85 00` in hex.
Each frame uses RAW on ties and checks the original bytes with CRC32.
DBR1 requires a matching reader and uses the same block limits as DRL1.

For prediction by partial matching use `dacoexec::ppm::compress` and
`dacoexec::ppm::decompress`. [DPP1](docs/ppm.md) stores one complete range
stream per compressed frame. Sixteen ASCII A bytes give `00 40 ff ff bf 00`.
The order-two model resets per frame. This project-specific variant uses
the DRL1 block limits and requires a DPP1 reader.

For Finite State Entropy use `dacoexec::fse::compress` and
`dacoexec::fse::decompress`. [DFE1](docs/fse.md) stores a standalone FSE
block in each compressed frame. The encoder uses table log 10 and two
interleaved states. Singleton alphabets and ties use RAW. DFE1 uses the
same block limits as DRL1 and requires a DFE1 reader.

Inputs are viewable ranges of `std::byte`, `char`, `signed char`, `unsigned char`,
or `char8_t`, including unsized and single-pass ranges. As with standard C++20
adaptors, move a move-only view when transferring ownership. Convenience
operations return `std::vector<std::byte>` and materialize the complete result.

For incremental output, use `compress_stream(input, destination, options)` or
`decompress_stream(archive, destination, options)` in any codec namespace.
Destinations can be output iterators accepting `std::byte`, `std::ostream`
objects, or lvalue sink objects providing `void write(std::span<std::byte const>)`.

```cpp
#include <dacoexec/ans.hpp>
#include <iterator>
#include <vector>

std::vector<std::byte> archive;
auto encoded = dacoexec::ans::compress_stream(input, std::back_inserter(archive),
    { .block_size_ = 64 * 1024 });
std::vector<std::byte> output;
auto decoded = dacoexec::ans::decompress_stream(archive, std::back_inserter(output),
    { .max_frame_size_ = 16 * 1024 * 1024, .max_output_bytes_ = 1024 * 1024 });
```

The throwing stream APIs have their own public `stream_options`, `decode_options`, and
`stream_statistics` value types. Options use the fields shown above. Block size
defaults to 1 MiB; block and frame limits must be between 1 and 16 MiB. Total
decoded output defaults to unrestricted; zero permits an empty archive only.
Statistics contain `input_bytes_`, `output_bytes_`, and `frames_` and are returned
only on success. Archive counts include framing; plain counts exclude it.
Streaming stages data per frame. Decoding verifies each frame before publishing
it. Source and destination exceptions propagate, and earlier accepted writes
remain after a later failure.

With those APIs, library-detected failures throw `dacoexec::exception`, derived from
`std::system_error`. Compare `code()` with the stable `dacoexec::errc` values:

```cpp
#include <dacoexec/error.hpp>

try {
    auto output = dacoexec::ans::decompress(archive);
} catch (dacoexec::exception const& error) {
    if (error.code() == dacoexec::errc::checksum_mismatch) {
        // A frame failed verification; its output was not published.
    } else {
        throw;
    }
}
```

All library error codes use `dacoexec::category()`, named `"dacoexec"`.
`invalid_archive`, `truncated_archive`, and `invalid_frame` describe framing;
`invalid_payload` describes malformed codec blocks; `checksum_mismatch` and
`output_limit_exceeded` identify verification and resource failures. Invalid
options use `invalid_argument` or `unsupported_coder`; invalid utility state,
counter overflow, and reported I/O failures use `invalid_state`,
`numeric_overflow`, and `io_error`. Fixed queues and arenas use
`capacity_exceeded`; exhausted bit or integer input uses `truncated_input`.
A configured unary-prefix bound uses `codeword_limit_exceeded`, independently
of decoded-output limits.
Allocation failures, stream exceptions enabled by the caller, and exceptions from client ranges, iterators, and sinks propagate
unchanged. Parallel errors retain their codes through `std::exception_ptr`;
cancellation remains a stopped completion.

This replaces the former `format_error`, `stream_error`, codec `decode_error`,
and library-generated standard validation exceptions. Update handlers for those
types to catch `dacoexec::exception` and inspect `code()`. Generic
`std::runtime_error` handlers still work. When catching `std::system_error`,
check the category before switching on the numeric value.

The header-only category has one identity across translation units within a
linked program. Identity across independently loaded shared libraries or DLLs
is not guaranteed; cross-module error-code comparison is not a supported ABI
contract without a shared category provider.

## Move-to-front transform

`dacoexec::mtf::encode` and `dacoexec::mtf::decode` take a `std::span<std::byte const>`
and return a `std::vector<std::byte>` of the same size, including for empty input.
Each call starts with bytes 0 through 255 in ascending order. Encoding writes
the current zero-based rank of each symbol. Decoding selects the symbol at
that rank. Both operations then move the selected symbol to the front, so an
immediate repetition has rank zero.

```cpp
#include <dacoexec/mtf.hpp>

using std::byte;
std::vector<byte> input{byte{2}, byte{2}, byte{1}, byte{2}};
auto ranks = dacoexec::mtf::encode(input);   // 2, 0, 2, 1
auto restored = dacoexec::mtf::decode(ranks);
```

MTF adds no framing or checksum. Every byte is a valid rank, so callers
must preserve block boundaries and check integrity separately. For N bytes,
each call uses N bytes of output and a 256-byte list plus constant bookkeeping.
The input span borrows the caller's storage.

## Burrows–Wheeler transform

`dacoexec::bwt::transform` takes a `std::span<std::byte const>` and returns
a `dacoexec::bwt::block`. Its `last_column_` is a byte vector containing the
last byte of each lexicographically sorted cyclic rotation. Equal rotations
are ordered by ascending start offset. The `std::uint32_t primary_index_`
is the zero-based row of the original block. Keep both fields together.

```cpp
#include <dacoexec/bwt.hpp>
#include <span>
#include <string_view>

std::string_view input = "banana";
auto block = dacoexec::bwt::transform(std::as_bytes(std::span(input)));
// The last column is "nnbaaa" and the primary index is 3.
auto restored = dacoexec::bwt::inverse(block.last_column_, block.primary_index_);
```

`inverse` accepts the last column as a `std::span<std::byte const>` and
the primary index as a `std::uint32_t`. It returns a `std::vector<std::byte>`
of the same length. Empty input maps to an empty column with index zero.
For nonempty columns the index must be smaller than the column length.
Both functions reject blocks over 16 MiB and `inverse` rejects invalid
indices with `dacoexec::exception` carrying `errc::invalid_argument`.
There is no sentinel, framing or integrity check. An in-range row can
produce different output if the column or row was corrupted.

For N borrowed input bytes the forward transform takes O(N log N) time.
Sorting uses three N-element arrays of 32-bit indices and a count array
of max(N, 256) such indices. Only the sorted offsets remain live when the
N-byte output is built. Peak buffer storage is 12N + 4 × max(N, 256)
bytes plus constant bookkeeping. Inversion takes O(N) time and uses
4N bytes for occurrence ranks, 1,024 bytes for cumulative starts and
N bytes for output.

## Views and bit I/O

```cpp
#include <dacoexec/views.hpp>
#include <array>
#include <cstdint>

namespace dv = dacoexec::views;
std::array<std::uint64_t, 3> values{1, 2, 13};
auto decoded = values | dv::encode::gamma() | dv::decode::gamma(values.size());
```

The `views::encode` and `views::decode` namespaces both offer `huffman(options)`,
`ans(options)`, `arithmetic(options)`, `lz77(options)`, `lz78(options)`,
`lzw(options)`, `bwt_rle(options)`, `ppm(options)` and `fse(options)`. They accept the
same byte ranges and codec option types as the corresponding stream functions,
and yield `std::byte` values. ANS encoding supports rANS and tANS selection.

```cpp
#include <dacoexec/views.hpp>
#include <algorithm>
#include <cstddef>
#include <iterator>
#include <string>
#include <vector>

namespace dv = dacoexec::views;
std::string input = "hello hello hello";
auto archive = input | dv::encode::huffman({ .block_size_ = 64 * 1024 });
std::vector<std::byte> stored;
std::ranges::copy(archive, std::back_inserter(stored));

auto decoded = stored | dv::decode::huffman({ .max_output_bytes_ = 1024 * 1024 });
std::vector<std::byte> restored;
std::ranges::copy(decoded, std::back_inserter(restored));

// Direct pipelines need no complete intermediate archive buffer.
auto round_trip = input
    | dv::encode::ans({ .coder_ = dacoexec::ans::entropy_coder::tans })
    | dv::decode::ans();
```

Archive views require bounded additional working memory, proportional to the
configured frame size and codec workspace. Storage owned by the input range is
excluded. Creating an adaptor validates options; applying it performs no
source iteration. Calling `begin()` only returns a cursor and performs no
producer work. The first dereference, increment, or end comparison prepares the
initial chunk: the archive header when encoding, or a verified frame when
decoding. Decoding verifies an entire frame, including its checksum and output
limit, before yielding any of that frame's bytes.

Advancing past a chunk's final byte does not prepare the next chunk. The next
dereference, increment, or end comparison prepares it when needed; those
operations can propagate processing exceptions. A counted consumer such as
`std::views::take` can stop exactly at a frame or archive-header boundary without
processing the next chunk. `std::views::take(0)` performs no producer work,
including on malformed archives or sources that throw when iteration starts.
Option validation still happens when creating the adaptor.

These are move-only, non-const, single-pass views. Iterator copies share the
current position; repeated `begin()` resumes the pass. Moving a view preserves
its iterators; destruction or replacing its state invalidates them. Ordinary
lvalue containers are borrowed and movable rvalue containers are owned through
`std::views::all`; any borrowed storage must survive iteration. Move a move-only
view when transferring it into another adaptor. Default and moved-from views
are empty. Both `range | adaptor` and `adaptor(range)` are supported; standalone
adaptor-to-adaptor composition is not provided.

Exhaust an encoding view to obtain a complete archive including END. Exhaust a
decoding view to validate END and reject trailing input. A consumer that stops
early, such as `std::views::take`, may leave later corruption undetected.
Destruction never drains a view. Processing exceptions propagate and permanently
end the pass; previously consumed bytes remain with the caller. Exceptions in
downstream consumers are outside this failure handling. The convenience codec
functions continue to materialize their complete result.

### Byte and block views

`views::bytes()` maps the supported byte input types to `std::byte` on
dereference. It preserves high bits and uses standard transform view semantics.
`views::blocks(n)` accepts the same inputs directly and yields
`std::vector<std::byte>` blocks of size `n` with a possibly shorter final block.
Empty input produces no blocks. Zero size throws `errc::invalid_argument`.
Blocks follow the single-pass rules above. Each reference is valid until
advancing the cursor. Copy or move the vector to retain it.

`views::encode::mtf()` and `views::decode::mtf()` operate one byte at a
time with one permutation for the entire pass. `views::encode::bwt()`
accepts blocks convertible to `std::span<std::byte const>` and yields
`bwt::block` values containing the last column and primary index.
`views::decode::bwt()` restores one byte vector per indexed block.
The same 16 MiB limit and primary index checks apply as in the block API.
These adaptors cache the current element and follow the single-pass rules
above. To flatten restored blocks, use `std::views::join`.

```cpp
#include <dacoexec/views.hpp>
#include <algorithm>
#include <ranges>
#include <string>

namespace dv = dacoexec::views;
std::string input = "banana banana";
auto restored = input | dv::blocks(6)
    | dv::encode::bwt() | dv::decode::bwt() | std::views::join
    | dv::encode::mtf() | dv::decode::mtf();
bool same = std::ranges::equal(restored, input | dv::bytes());
```

### Raw DEFLATE views

`views::encode::deflate(options)` and `views::decode::deflate(options)`
use the [raw DEFLATE](docs/deflate.md) format and the same option types
as the streaming functions. They share the single-pass cursor behavior
of archive views. Encoding stages one block at a time. Decoding yields
bytes from a literal, stored byte or match as soon as it is available.
A later error can follow valid output. Exhaust the decoder to validate
the final block and reject trailing bytes. Raw DEFLATE has no checksum.

```cpp
#include <dacoexec/views.hpp>
#include <string>

namespace dv = dacoexec::views;
std::string input = "hello hello hello";
auto restored = input | dv::encode::deflate({ .block_size_ = 8 })
    | dv::decode::deflate({ .max_output_bytes_ = input.size() });
```

### Integer and bit views

Integer adaptors include `encode::gamma()`, `encode::delta()`,
`encode::golomb(divisor)`, and `encode::rice(shift)`. Decoders take a count:
`decode::gamma(count)`, `decode::delta(count)`, `decode::golomb(divisor, count)`,
and `decode::rice(shift, count)`. Golomb/Rice decoders optionally accept
`views::decode_limits{ .max_unary_bits_ = limit }`; the limit excludes the
terminating zero. Gamma/Delta accept positive unsigned integers; Golomb/Rice
accept zero as well. Divisors must be positive and shifts less than 64.
Integer adaptors stage one integer at a time and yield bool bits or uint64 values;
iterator copies share a pass. They carry no archive framing or integer count.

Signed input can be mapped lazily with `encode::zigzag()` and restored with
`decode::zigzag()`. These accept signed and unsigned integers respectively,
up to 64 bits, and yield `uint64_t` and `int64_t`. For Gamma/Delta, use
`encode::positive()` to add one and `decode::positive()` to subtract one:

```cpp
std::vector<int> values{ -2, -1, 0, 1, 2 };
auto restored = values
    | dv::encode::zigzag()
    | dv::encode::positive()
    | dv::encode::gamma()
    | dv::decode::gamma(values.size())
    | dv::decode::positive()
    | dv::decode::zigzag();
```

Mapping adaptors use `std::views::transform`: they compute on dereference
without caching and preserve the source's traversal capabilities. Both call
and pipe syntax are supported. Unsigned mappings reject signed input; all
mappings reject bool and floating-point input. Positive encoding rejects
`UINT64_MAX` with `errc::numeric_overflow`; positive decoding rejects zero with
`errc::invalid_argument`. Errors occur on dereference. Consequently, ZigZag of
`INT64_MIN` works with Rice/Golomb but cannot be shifted into Gamma/Delta's
positive domain.

`views::bits()` unpacks byte input as MSB-first bool bits. `<dacoexec/bit.hpp>`
provides `bit_reader`, `bit_sequence`, `bit_writer`, and `bit_output_iterator`.
The reader borrows a byte span with an explicit valid-bit count. The writer
accepts an output iterator; call `finish()` to flush it and obtain the padding
bit count. Retain that count when packing integer-encoded bits. Integer primitive
functions and scalar integer mapping helpers are private.

## Parallel execution

Enable `dacoexec_BUILD_EXECUTION`, request the installed `execution` component,
and link `dacoexec::execution` to use `<dacoexec/execution.hpp>`.

```cpp
#include <dacoexec/execution.hpp>
#include <stdexec/execution.hpp>

auto sender = dacoexec::huffman::compress_parallel_on(scheduler, input, destination,
    { .block_size_ = 64 * 1024, .max_in_flight_ = 4 });
auto result = stdexec::sync_wait(std::move(sender));
```

Both namespaces also provide verified parallel decompression:

```cpp
auto sender = dacoexec::huffman::decompress_parallel_on(scheduler, archive, destination,
    { .max_frame_size_ = 16 * 1024 * 1024,
      .max_output_bytes_ = 256 * 1024 * 1024,
      .max_in_flight_ = 4 });
auto result = stdexec::sync_wait(std::move(sender));
```

`parallel_decode_options` bounds each frame, total decoded output, and the number
of frames per batch. Frames are parsed sequentially and decoded and checksum
verified concurrently. Output limits are reserved before decoding. Each batch
is written only after all its frames verify; parsing or worker errors discard
that batch. END and exact EOF are required. A sink error may leave partial output.

The ANS namespace offers the same operations, including rANS and tANS decoding.
Each lazy, single-use sender completes with the codec's public
`stream_statistics`. Writes stay in source
order; outstanding work drains on failure or cancellation. Earlier writes remain.
Lvalue sources, sink/ostream objects, output storage, and scheduler contexts must
outlive completion. Output iterator adapters are owned by the sender. The generic
ordered sender is private. The core target and umbrella never require stdexec.

## Snappy

Use [`<dacoexec/snappy.hpp>`](docs/snappy.md) for framed streams. Each
data chunk carries a masked CRC32C that is checked before delivery. The
C++ `compress_block` and `decompress_block` operations handle raw Snappy
blocks, including their unsigned length prefix.

## LZ4 frames

Use [`<dacoexec/lz4.hpp>`](docs/lz4.md) for framed `compress`, `decompress`,
`compress_stream` and `decompress_stream`. The writer produces independent
blocks and a content checksum. The reader accepts linked blocks,
concatenated frames and skippable frames. Use `compress_block` and
`decompress_block` for raw blocks with externally supplied boundaries.

## bzip2 members

Use [`<dacoexec/bzip2.hpp>`](docs/bzip2.md) to encode one BZh member
and decode one or more concatenated members. Each block reaches a sink
after its own CRC passes, before the final combined CRC check. The
decoder rejects legacy randomized blocks. Native BWT-RLE uses DBR1.

## gzip members

Use [`<dacoexec/gzip.hpp>`](docs/gzip.md) to write a deterministic gzip
member or read a sequence of members. `dacoexec::gzip` provides `compress`,
`decompress`, `compress_stream` and `decompress_stream`. The output limit
applies across the entire sequence. A sink may receive each member's
plaintext before the decoder checks its CRC32 and size. The CLI publishes
output only after validating the last member and reaching EOF.

## zlib streams

Use [`<dacoexec/zlib.hpp>`](docs/zlib.md) for a single RFC 1950 stream.
`dacoexec::zlib` provides `compress`, `decompress`, `compress_stream` and
`decompress_stream`. The decoder rejects preset dictionaries and trailing
data. Streaming sinks may receive the entire plaintext before the Adler-32
check. The CLI publishes output only after successful validation.

## Raw DEFLATE

Use `<dacoexec/deflate.hpp>` for one [RFC 1951](https://www.rfc-editor.org/rfc/rfc1951.html)
stream. The encoder compares fixed, stored and dynamic blocks at each
block boundary and breaks ties in that order. Both directions use raw bytes
without a zlib or gzip wrapper, preset dictionary or concatenated stream.
See [DEFLATE](docs/deflate.md) for block selection, memory bounds and zlib
interoperability.

```cpp
#include <array>
#include <dacoexec/deflate.hpp>
#include <sstream>

int main()
{
  auto encoded = dacoexec::deflate::compress(std::array{'A'});
  auto decoded = dacoexec::deflate::decompress(encoded);
  std::ostringstream sink;
  auto stats = dacoexec::deflate::decompress_stream(encoded, sink, {.max_output_bytes_ = 1});
  return decoded.size() == 1 && sink.str() == "A" && stats.blocks_ == 1 ? 0 : 1;
}
```

All four functions accept single-pass byte ranges. `compress` returns a byte
vector and `compress_stream` writes to a sink. Both accept `stream_options`
with `block_size_` in 1–65535, default 65535. An empty source emits one final
fixed block. `decompress` and `decompress_stream` accept `decode_options`.
The default `max_output_bytes_` is `UINT64_MAX`. Set a smaller bound on
untrusted data. The decoder checks it before each stored block, literal and
match and throws `output_limit_exceeded` on overflow of the configured limit.
Streaming accepts a byte output iterator, ostream or `write(span<const byte>)`
sink. Successful `stream_statistics` count `input_bytes_`, `output_bytes_` and
`blocks_`, including empty blocks.

A short stream raises `truncated_input`. Structural errors and extra bytes
after the final block raise `invalid_payload`. Unused bits in the last byte
are ignored. The decoder uses length symbol 285 for 258 and rejects the
out-of-range extension 31 for symbol 284. Raw DEFLATE has no checksum.
A sink may receive a prefix before failure. The CLI writes to a temporary file
and publishes the result only after a successful operation.

Streaming decoder workspace is bounded independently of output length. Allow 32 KiB
for history, 4 KiB for pending output, up to two dynamic Huffman trees,
337 unsigned code widths and constant-size counters, cursors and bit state.
The fixed trees are shared. Source and destination storage are additional.
The vector overload retains the entire decoded output.

## CLI

The [format registry](docs/archive-formats.md#registry) maps each selector to
its archive magic and C++ namespace. The [phase-two measurements](docs/codec-matrix-v2.md)
compare size, throughput and peak allocation for streams, blocks, transforms
and typed data. The [phase-one results](docs/codec-matrix.md) remain available.

```sh
dacoexec compress --algorithm huffman input.bin output.dhf
dacoexec decompress output.dhf restored-huffman.bin
dacoexec compress --algorithm adaptive-huffman input.bin output.dah
dacoexec decompress output.dah restored-adaptive.bin
dacoexec compress --algorithm rans input.bin output.dan
dacoexec decompress output.dan restored-rans.bin
dacoexec compress --algorithm rans4 --block-size 32768 input.bin output-rans4.dan
dacoexec decompress output-rans4.dan restored-rans4.bin
dacoexec compress --algorithm tans --table-log 10 input.bin output-tans.dan
dacoexec decompress output-tans.dan restored-tans.bin
dacoexec compress --algorithm arithmetic input.bin output.dac
dacoexec decompress output.dac restored-arithmetic.bin
dacoexec compress --algorithm rle input.bin output.drl
dacoexec decompress --max-output-size 1048576 output.drl restored-rle.bin
dacoexec compress --algorithm lz77 input.bin output.d77
dacoexec decompress output.d77 restored-lz77.bin
dacoexec compress --algorithm lzss input.bin output.dss
dacoexec decompress output.dss restored-lzss.bin
dacoexec compress --algorithm lz78 input.bin output.d78
dacoexec decompress output.d78 restored-lz78.bin
dacoexec compress --algorithm lzw input.bin output.dlw
dacoexec decompress output.dlw restored-lzw.bin
dacoexec compress --algorithm bwt-rle input.bin output.dbr
dacoexec decompress output.dbr restored-bwt-rle.bin
dacoexec compress --algorithm range1 input.bin range1.dcr
dacoexec decompress range1.dcr restored-range1.bin
dacoexec compress --algorithm range2 input.bin range2.dcr
dacoexec decompress range2.dcr restored-range2.bin
dacoexec compress --algorithm ppm-c input.bin ppm-c.dpc
dacoexec decompress ppm-c.dpc restored-ppm-c.bin
dacoexec compress --algorithm ppm-d input.bin ppm-d.dpc
dacoexec decompress ppm-d.dpc restored-ppm-d.bin
dacoexec compress --algorithm ppm input.bin output.dpp
dacoexec decompress output.dpp restored-ppm.bin
dacoexec compress --algorithm fse input.bin output.dfe
dacoexec decompress output.dfe restored-fse.bin
dacoexec compress --algorithm snappy input.bin stream.sz
dacoexec decompress --format snappy --max-output-size 1048576 stream.sz restored-snappy.bin
dacoexec compress --algorithm lz4 --block-size 65536 input.bin stream.lz4
dacoexec decompress --format lz4 --max-output-size 1048576 stream.lz4 restored-lz4.bin
dacoexec compress --algorithm bzip2 --level 9 input.bin stream.bz2
dacoexec decompress --format bzip2 --max-output-size 1048576 stream.bz2 restored-bzip2.bin
dacoexec compress --algorithm gzip input.bin stream.gz
dacoexec decompress --format gzip --max-output-size 1048576 stream.gz restored-gzip.bin
dacoexec compress --algorithm zlib input.bin stream.z
dacoexec decompress --format zlib --max-output-size 1048576 stream.z restored-zlib.bin
dacoexec compress --algorithm deflate input.bin raw.deflate
dacoexec decompress --format deflate --max-output-size 1048576 raw.deflate restored.bin
```

The CLI detects native archives by magic. The `arithmetic` selector writes
static range frames. Raw DEFLATE requires explicit selection and carries
no checksum. Native blocks default to 1 MiB and accept sizes from 1 byte
through 16 MiB. DEFLATE, zlib and gzip default to 65535 bytes and accept 1 through 65535.
LZ4 accepts 65536 (default), 262144, 1048576 or 4194304 bytes. Use
`--format lz4` explicitly. The output cap applies across all frames.
Snappy accepts 1 through 65536 plaintext bytes per chunk (default 65536).
Use `--format snappy` explicitly. The output cap applies across all chunks.
bzip2 takes `--level` from 1 through 9 (default 9) in units of 100000
bytes after the first RLE. It rejects `--block-size` and `--table-log`.
Use `--format bzip2` explicitly. The output cap applies across all members.
Enable `dacoexec_BUILD_CLI` to build the CLI. CLI11 is a private dependency.

## Install

```shell
cmake -S . -B build -G Ninja \
  -DCMAKE_BUILD_TYPE=Release \
  -DCMAKE_CXX_STANDARD=20 \
  -DCMAKE_CXX_EXTENSIONS=OFF

cmake --build build
cmake --install build --prefix /tmp/dacoexec-install
```

The installed prefix contains `include/dacoexec/dacoexec.hpp` and `lib/cmake/dacoexec/` (or the platform `CMAKE_INSTALL_LIBDIR`). Pass that prefix as `CMAKE_PREFIX_PATH`.

## Use without installing

```cmake
add_subdirectory(path/to/dacoexec)
target_link_libraries(app PRIVATE dacoexec::dacoexec)
```

`FetchContent` works the same way. As a subproject, tests, installation, and developer tools stay off unless the parent turns them on. The embedded project does not change the parent's language mode or compiler flags.

## Build the tests

```shell
cmake -S . -B build -G Ninja \
  -DCMAKE_BUILD_TYPE=Debug \
  -DCMAKE_CXX_STANDARD=20 \
  -DCMAKE_CXX_STANDARD_REQUIRED=ON \
  -DCMAKE_CXX_EXTENSIONS=OFF \
  -Ddacoexec_BUILD_TESTS=ON

cmake --build build
ctest --test-dir build --output-on-failure
```

A core-only configure (`-Ddacoexec_BUILD_TESTS=OFF`) does not download Catch2 or stdexec.

## Options

| Option | Standalone | Subproject | Purpose |
| --- | --- | --- | --- |
| `dacoexec_BUILD_TESTS` | ON | OFF | Catch2 smoke tests and consumer fixtures |
| `dacoexec_BUILD_CLI` | OFF | OFF | Build the CLI11 compression/decompression executable |
| `dacoexec_BUILD_FUZZ_TESTS` | OFF | OFF | Rejected until codec fuzz targets exist |
| `dacoexec_BUILD_BENCHMARKS` | OFF | OFF | Rejected until benchmark targets exist |
| `dacoexec_INSTALL` | ON | OFF | Install rules for `dacoexec::dacoexec` |
| `dacoexec_WARNINGS_AS_ERRORS` | ON | OFF | Internal targets only |
| `dacoexec_ENABLE_CLANG_TIDY` | OFF | OFF | Developer or CI opt-in |
| `dacoexec_ENABLE_CPPCHECK` | OFF | OFF | Developer or CI opt-in |
| `dacoexec_ENABLE_FORMATTING` | OFF | OFF | Download formatting targets |

Sanitizers are also off until requested (`dacoexec_ENABLE_SANITIZER_ADDRESS`, `dacoexec_ENABLE_SANITIZER_UNDEFINED`, and the other `dacoexec_ENABLE_SANITIZER_*` options). Warning and sanitizer flags stay on the internal `dacoexec_options` and `dacoexec_warnings` targets. They are not part of the installed package.

## Development

Nix shells:

| Command | Compiler |
| --- | --- |
| `nix develop` | Clang 22 |
| `nix develop .#clang` | Clang 22 |
| `nix develop .#gcc` | GCC 16 |
| `nix develop .#clang16` | Clang 16 with its libc++ |
| `nix develop .#gcc12` | GCC 12 |

The existing presets `unixlike-clang-debug`, `unixlike-clang-release`, `unixlike-gcc-debug`, `unixlike-gcc-release`, and the Windows MSVC and clang-cl presets configure a strict C++20 build with tests enabled. See [Building](README_building.md).

## More details

* [Dependency setup](README_dependencies.md)
* [Building](README_building.md)
* [Troubleshooting](README_troubleshooting.md)
* [Docker](README_docker.md)

For [four interleaved rANS states](docs/rans4.md), select
`dacoexec::ans::entropy_coder::rans4` in `stream_options::coder_` or
`--algorithm rans4` in the CLI. Older DAN1 readers reject tag `03`.

The ANS facade also supports `dacoexec::ans::entropy_coder::tans` through
`stream_options::coder_`; the CLI accepts `--algorithm tans`. rANS remains the
default. See [tANS format and options](docs/tans.md) for table-log limits,
bitstream details, and compatibility with older DAN1 readers.

Arithmetic coding uses the DAC1 archive format and static or adaptive order-0
integer range coding, or fixed and context-adaptive binary arithmetic coding.
Include `<dacoexec/arithmetic.hpp>` for `arithmetic::compress`,
`decompress`, `compress_stream`, and `decompress_stream`. Options, byte range
support, sink types, statistics, and verification follow the Huffman and ANS
conventions. `stream_options::coder_` defaults to `entropy_coder::static_range`;
select `entropy_coder::adaptive_range` for a model updated after each byte,
with no transmitted frequency table. Select `entropy_coder::binary` for MSB-first
bit coding with one fixed binary model per frame. Select `entropy_coder::context_binary`
for 32 adaptive binary models selected by bit position and two-bit history,
with no transmitted model metadata. All models reset at frame boundaries.

```cpp
auto archive = dacoexec::arithmetic::compress(input, { .block_size_ = 65536 });
auto restored = dacoexec::arithmetic::decompress(archive);
auto adaptive = dacoexec::arithmetic::compress(
    input, { .coder_ = dacoexec::arithmetic::entropy_coder::adaptive_range });
auto binary = dacoexec::arithmetic::compress(
    input, { .coder_ = dacoexec::arithmetic::entropy_coder::binary });
auto contextual = dacoexec::arithmetic::compress(
    input, { .coder_ = dacoexec::arithmetic::entropy_coder::context_binary });
auto lazy = input | dacoexec::views::encode::arithmetic()
                  | dacoexec::views::decode::arithmetic();
```

With `<dacoexec/execution.hpp>` and `dacoexec::execution`, arithmetic also exposes
`compress_parallel_on` and `decompress_parallel_on`. They use bounded batches,
ordered output, and the same lifetime and verification contracts as the other
codecs. Parallel compression produces the same archive bytes as sequential
compression with the same block size.

The CLI detects DAC1 automatically and applies `--max-output-size` and atomic
output publication in the same way as its other archive formats.
See [static range benchmarks](docs/static-range-benchmarks.md) for stage timings
and complete-archive comparisons against Huffman, rANS, and tANS.
