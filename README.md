# dacoexec

Header-only C++20 Huffman, adaptive Huffman, ANS, arithmetic, run-length, LZ77, LZSS, raw LZF, LZ4, Snappy, LZ78, LZW, PPM, FSE, Zstandard, LZMA, LZMA2, XZ, Brotli, FLAC, bzip2, gzip, zlib, raw DEFLATE and block-sorting compression
with move-to-front and Burrows–Wheeler byte transforms. The library
also reads and writes ZIP, TAR and 7z archives and PNG, GIF, QOI and
TIFF images. The core
`dacoexec::dacoexec` CMake target has no third-party dependencies.

```cmake
find_package(dacoexec CONFIG REQUIRED)
add_executable(consumer main.cpp)
target_link_libraries(consumer PRIVATE dacoexec::dacoexec)
```

## Supported API

Include a public header from the table. The [native support matrix](docs/codec-migration.md)
lists the available operations and tested profiles. For decoding without
exceptions or internal allocation, include the selected
[decoder header](docs/strict-decoding.md#strict-headers-and-capability-checks)
directly and supply caller-owned storage.

| Header | Interface |
| --- | --- |
| `<dacoexec/dacoexec.hpp>` | Dependency-free umbrella for native hosts |
| `<dacoexec/huffman.hpp>` | [Native DHF1 encoding](docs/encoding.md) |
| `<dacoexec/huffman_decoder.hpp>` | [Verified DHF1 decoding](docs/dhf1.md) |
| `<dacoexec/adaptive_huffman.hpp>` | [DAH1 adaptive Huffman archives](docs/adaptive_huffman.md) |
| `<dacoexec/adaptive_huffman_decoder.hpp>` | [Verified DAH1 decoding](docs/adaptive_huffman.md) |
| `<dacoexec/ans.hpp>` | ANS archive compression |
| `<dacoexec/ans_decoder.hpp>` | Checked [DAN1](docs/dan1.md) decoding |
| `<dacoexec/arithmetic.hpp>` | [DAC1 range and binary encoding](docs/dac1.md) |
| `<dacoexec/arithmetic_decoder.hpp>` | Verified DAC1 decoding |
| `<dacoexec/encoder.hpp>` | [Native source, sink and completion contracts](docs/encoding.md) |
| `<dacoexec/rle.hpp>` | Run-length archive encoding and decoder |
| `<dacoexec/rle_decoder.hpp>` | Incremental DRL1 decoder with caller storage |
| `<dacoexec/decoder.hpp>` | Step statuses and decoder progress |
| `<dacoexec/result.hpp>`, `<dacoexec/errc.hpp>` | [Results and diagnostics](docs/strict-decoding.md) |
| `<dacoexec/trace.hpp>` | [Observed DEFLATE, zlib and gzip steps and encoder choices](docs/tracing.md) |
| `<dacoexec/lz77.hpp>` | [D771 LZ77 archives](docs/lz77.md) |
| `<dacoexec/lz77_decoder.hpp>` | [Verified D771 decoding](docs/lz77.md) |
| `<dacoexec/lzss.hpp>` | [DSS1 LZSS archives](docs/lzss.md) |
| `<dacoexec/lzss_decoder.hpp>` | [Verified DSS1 decoding](docs/lzss.md) |
| `<dacoexec/lzf_decoder.hpp>` | [Strict raw LZF decoding](docs/lzf.md) |
| `<dacoexec/lzf.hpp>` | [Raw LZF blocks with caller-supplied sizes](docs/lzf.md) |
| `<dacoexec/snappy_decoder.hpp>` | [Strict Snappy decoding](docs/snappy.md) |
| `<dacoexec/snappy.hpp>` | [Snappy framed streams and raw blocks](docs/snappy.md) |
| `<dacoexec/zstd.hpp>`, `<dacoexec/zstd_decoder.hpp>` | [Zstandard frames](docs/zstd.md) |
| `<dacoexec/lzma.hpp>`, `<dacoexec/lzma_decoder.hpp>` | [LZMA1 and .lzma files](docs/lzma.md) |
| `<dacoexec/lzma2.hpp>`, `<dacoexec/lzma2_decoder.hpp>` | [Raw LZMA2](docs/xz.md) |
| `<dacoexec/xz.hpp>`, `<dacoexec/xz_decoder.hpp>` | [XZ streams](docs/xz.md) |
| `<dacoexec/brotli.hpp>`, `<dacoexec/brotli_decoder.hpp>` | [Brotli streams](docs/brotli.md) |
| `<dacoexec/flac.hpp>`, `<dacoexec/flac_decoder.hpp>`, `<dacoexec/pcm.hpp>` | [FLAC and signed PCM](docs/flac.md) |
| `<dacoexec/lz4_decoder.hpp>` | [Strict LZ4 decoding](docs/lz4.md) |
| `<dacoexec/lz4.hpp>` | [LZ4 frames and raw blocks](docs/lz4.md) |
| `<dacoexec/lz78.hpp>` | [D781 LZ78 archives](docs/lz78.md) |
| `<dacoexec/lz78_decoder.hpp>` | [Verified D781 decoding](docs/lz78.md) |
| `<dacoexec/lzw.hpp>` | [DLW1 LZW archives](docs/lzw.md) |
| `<dacoexec/lzw_decoder.hpp>` | [Verified DLW1 decoding](docs/lzw.md) |
| `<dacoexec/bwt_rle.hpp>` | Block-sorting archive compression and decompression |
| `<dacoexec/bwt_rle_decoder.hpp>` | Verified DBR1 decoding |
| `<dacoexec/context_range.hpp>` | [Order-one and order-two range archives](docs/context_range.md) |
| `<dacoexec/context_range_decoder.hpp>` | Verified DCR1 decoding |
| `<dacoexec/ppm3.hpp>` | [Order-three PPM-C and PPM-D archives](docs/ppm3.md) |
| `<dacoexec/ppm3_decoder.hpp>` | Verified DPC1 decoding |
| `<dacoexec/ppm.hpp>` | Order-two PPM archive compression and decompression |
| `<dacoexec/ppm_decoder.hpp>` | Verified DPP1 decoding |
| `<dacoexec/fse.hpp>` | Finite State Entropy archive encoding and verified decoding |
| `<dacoexec/fse_decoder.hpp>` | Verified DFE1 decoding |
| `<dacoexec/archive.hpp>` | Shared archive metadata and seekable memory source |
| `<dacoexec/image.hpp>` | [Checked raster dimensions, channel order, depth and stride](docs/png.md#samples-and-layout) |
| `<dacoexec/gif.hpp>`, `<dacoexec/gif_decoder.hpp>` | [GIF indexed images and composited animations](docs/gif.md) |
| `<dacoexec/tiff.hpp>`, `<dacoexec/tiff_decoder.hpp>` | [Classic TIFF and BigTIFF pages](docs/tiff.md) |
| `<dacoexec/qoi.hpp>`, `<dacoexec/qoi_decoder.hpp>` | [QOI RGB8 and RGBA8 images](docs/qoi.md) |
| `<dacoexec/png.hpp>`, `<dacoexec/png_decoder.hpp>` | [Static PNG with all five filters and Adam7](docs/png.md) |
| `<dacoexec/tar.hpp>`, `<dacoexec/tar_decoder.hpp>` | [Streaming ustar and pax, with optional gzip or bzip2](docs/tar.md) |
| `<dacoexec/zip_decoder.hpp>` | [ZIP32 and ZIP64 listing and selected-entry verification](docs/zip.md) |
| `<dacoexec/zip.hpp>` | [ZIP creation with Store and Deflate](docs/zip.md#writing) |
| `<dacoexec/seven_zip_decoder.hpp>`, `<dacoexec/seven_zip.hpp>` | [7z listing, solid-folder replay and non-solid creation](docs/seven_zip.md) |
| `<dacoexec/deflate.hpp>` | Raw DEFLATE compression |
| `<dacoexec/deflate_decoder.hpp>` | Incremental raw DEFLATE decoding |
| `<dacoexec/bzip2_decoder.hpp>` | [Strict BZh decoding](docs/bzip2.md) |
| `<dacoexec/bzip2.hpp>` | [BZh blocks and concatenated bzip2 members](docs/bzip2.md) |
| `<dacoexec/gzip.hpp>`, `<dacoexec/gzip_decoder.hpp>` | [RFC 1952 gzip members with CRC32](docs/gzip.md) |
| `<dacoexec/zlib.hpp>`, `<dacoexec/zlib_decoder.hpp>` | [RFC 1950 streams with Adler-32](docs/zlib.md) |
| `<dacoexec/mtf.hpp>` | Move-to-front block encoding and decoding |
| `<dacoexec/numeric.hpp>` | [Reversible differences, XOR, byte and bit shuffle](docs/numeric.md) |
| `<dacoexec/packing.hpp>` | [Fixed-width packing, frame of reference and Simple-8b](docs/packing.md) |
| `<dacoexec/timeseries.hpp>` | [Gorilla-style timestamp and value blocks](docs/timeseries.md) |
| `<dacoexec/integer.hpp>` | [Integer codes, including Gamma, Delta, Rice, Golomb and LEB128](docs/integer.md) |
| `<dacoexec/bwt.hpp>` | Burrows–Wheeler block transform and inverse |
| `<dacoexec/views.hpp>` | Byte normalization, checked blocks, bit unpacking, move-to-front and ZigZag adaptors |
| `<dacoexec/bit.hpp>` | MSB-first bit reader over a byte span. The writer targets a mutable byte span or host output iterator. |
| `<dacoexec/error.hpp>` | Error category and standard error-code conversion for host reporting |
| `<dacoexec/execution.hpp>` | Optional parallel compression and decompression with stdexec |

Everything under `dacoexec/detail/` is unsupported implementation, including
codec classes, trees, codebooks, frequency tables, probability models, block and
frame representations, serialization, node storage, and
generic sender machinery. These headers are installed so templates can compile;
installation does not make their declarations API. Old subsystem header paths
and low-level namespaces have been removed; there are no compatibility wrappers.

## Codecs

See [native encoding](docs/encoding.md), [incremental decoding](docs/strict-decoding.md)
and [host error handling](docs/codec-migration.md#host-error-handling).

For ANS use [DAN1](docs/dan1.md). Every frame selects its own coder and
starts with fresh model state. The writer estimates probabilities automatically.
Huffman uses DHF1, adaptive Huffman uses DAH1, ANS uses DAN1, and arithmetic uses DAC1. Existing archive bytes and checksum validation
are preserved. Decompression requires the matching codec.

For DAH1 use `adaptive_huffman::encode` and the [verified decoder](docs/adaptive_huffman.md).

For DHF1 use `huffman::encode` and the [verified decoder](docs/dhf1.md#library-usage).

For repeated bytes use `dacoexec::rle::encode` and `dacoexec::rle::decoder`.
[DRL1](docs/rle.md) stores independent frames with a tag, original and stored
lengths, and CRC32. For example, four ASCII A bytes encode to the packet
`81 41` in hex. Frames use RAW whenever packets would tie or expand the input.
The default block is 1 MiB and the maximum is 16 MiB. DRL1 requires a
DRL1-aware reader. The decoder uses [span I/O](docs/rle.md) and returns
failures directly. The [native encoder](docs/encoding.md)
accepts input and output callbacks and returns a checked result.

For repeated sequences use `dacoexec::lz77::encode` and
`dacoexec::lz77::decoder`. [D771](docs/lz77.md) resets its 32 KiB window
per frame and uses RAW on ties. Six ASCII A bytes encode to the body
`02 41 01 00 02` in hex. This sequential format requires a D771 reader
and uses the same block limits as DRL1.

For phrase dictionaries use `dacoexec::lz78::encode` and
`dacoexec::lz78::decoder`. [D781](docs/lz78.md) pairs a little-endian
16-bit prefix index with a suffix byte. The candidate for `ABA` is
`00 00 41 00 00 42 01 00` before RAW fallback. Each frame starts a fresh
dictionary, which resets after insertion 65535. D781 requires a matching
reader and uses the same block limits as DRL1.

For fixed-width LZW use `dacoexec::lzw::encode` and
`dacoexec::lzw::decoder`. [DLW1](docs/lzw.md) packs 12-bit codes MSB
first. The candidate for `AAA` is `04 11 00`, a tie that selects RAW.
Each frame starts with 256 literals and freezes at 4096 entries.
DLW1 uses the same block limits as DRL1 and requires a DLW1 reader.

For block sorting use `dacoexec::bwt_rle::encode` and
`dacoexec::bwt_rle::decoder`. [DBR1](docs/bwt_rle.md) stores a four-byte
primary row followed by RLE packets of move-to-front ranks from the BWT
last column. Nine ASCII A bytes give `00 00 00 00 00 41 85 00` in hex.
Each frame uses RAW on ties and checks the original bytes with CRC32.
DBR1 requires a matching reader and uses the same block limits as DRL1.

For prediction by partial matching use `dacoexec::ppm::encode` and
`dacoexec::ppm::decoder`. [DPP1](docs/ppm.md) stores one complete range
stream per compressed frame. Sixteen ASCII A bytes give `00 40 ff ff bf 00`.
The order-two model resets per frame. This project-specific variant uses
the DRL1 block limits and requires a DPP1 reader.

For Finite State Entropy use `dacoexec::fse::encode` and
`dacoexec::fse::decoder`. [DFE1](docs/fse.md) stores a standalone FSE
block in each compressed frame. The encoder uses table log 10 and two
interleaved states. Singleton alphabets and ties use RAW. DFE1 uses the
same block limits as DRL1 and requires a DFE1 reader.

Byte adaptors accept viewable ranges of `std::byte`, `char`,
`signed char`, `unsigned char` or `char8_t`, including unsized and
single-pass ranges. As with standard C++20 adaptors, move a move-only
view when transferring ownership. [Block transforms and integer
operations](docs/checked-utilities.md) accept caller storage and return
a checked result.

For DHF1, DAH1, DAC1, DAN1, DRL1, D771, DSS1, D781, DLW1, DBR1, DCR1, DPP1, DPC1, DFE1,
raw DEFLATE, zlib, gzip, LZF, LZ4, Snappy, Zstandard, LZMA, LZMA2, XZ, Brotli, FLAC and bzip2,
use the [native encoder](docs/encoding.md) with source and sink callbacks.
Check both the result and `encode_status::complete` before using its
output. For decoding use the
[strict decoder](docs/strict-decoding.md#strict-headers-and-capability-checks)
with input and output spans. The [step loop](docs/rle.md) shows how to
supply new pages, handle failures and check completion. For native
archives, supply `decoder::workspace_size(max_frame_size_)` bytes.
Choose a limit that accommodates both plaintext and payload sizes in
each frame. For LZF, LZ4, Snappy, Zstandard, LZMA, LZMA2, XZ, Brotli, FLAC and bzip2 pass the complete limits object
to the workspace query. Use `block_decoder` and `encode_block` for raw
LZ4 and Snappy blocks. LZF uses `decoder` and `encode` for its raw format.

All native archive decoders, including ANS, use the checked step API.
Each decoder verifies a frame before publishing any of its output.

All library error codes use `dacoexec::category()`, named `"dacoexec"`.
`invalid_archive`, `truncated_archive`, and `invalid_frame` describe framing;
`invalid_payload` describes malformed codec blocks; `checksum_mismatch` and
`output_limit_exceeded` identify verification and resource failures. Invalid
options use `invalid_argument` or `unsupported_coder`; invalid utility state,
counter overflow, and reported I/O failures use `invalid_state`,
`numeric_overflow`, and `io_error`. Fixed queues and arenas use
`capacity_exceeded`; exhausted bit or integer input uses `truncated_input`.
A configured unary-prefix bound uses `codeword_limit_exceeded`, independently
of decoded-output limits. Encoders report a plaintext input cap with `input_limit_exceeded`.
Allocation failures, stream exceptions enabled by the caller, and exceptions from client ranges, iterators, and sinks propagate
unchanged. Parallel codecs report `dacoexec::failure`, host exceptions use
`std::exception_ptr` and cancellation produces a stopped completion.

For checked operations, call `error_if()` and inspect the diagnostic's
`code_` and `field_`. Read `bit_offset_` when `has_offset_` is true.
Include `<dacoexec/error.hpp>` and use `dacoexec::make_error_code(*error)`
to format a diagnostic at the host boundary. Check the category before
switching on the numeric value of a system error.

The header-only category has one identity across translation units within a
linked program. Identity across independently loaded shared libraries or DLLs
is not guaranteed; cross-module error-code comparison is not a supported ABI
contract without a shared category provider.

## Move-to-front transform

`dacoexec::mtf::encode` and `dacoexec::mtf::decode` write N output bytes
for N input bytes. Use disjoint spans or exactly the same storage.
A short destination gives `errc::capacity_exceeded`. Check for success before using the output.
Each call starts with bytes 0 through 255 in ascending order. Encoding writes
the current zero-based rank of each symbol. Decoding selects the symbol at
that rank. Both operations then move the selected symbol to the front, so an
immediate repetition has rank zero.

```cpp
#include <dacoexec/mtf.hpp>
#include <vector>

using std::byte;
std::vector<byte> input{byte{2}, byte{2}, byte{1}, byte{2}};
std::vector<byte> ranks(input.size());
auto encoded = dacoexec::mtf::encode(input,ranks);   // 2, 0, 2, 1
std::vector<byte> restored(input.size());
bool ok = encoded.has_value() && dacoexec::mtf::decode(ranks,restored).has_value();
```

MTF adds no framing or checksum. Every byte is a valid rank, so callers
must preserve block boundaries and check integrity separately. For N bytes,
each call uses N bytes of output and a 256-byte list plus constant bookkeeping.
The input span borrows the caller's storage.

## Burrows–Wheeler transform

`dacoexec::bwt::transform` writes the last byte of each lexicographically
sorted cyclic rotation. Equal rotations are ordered by ascending start
offset. Keep the last column and the returned primary row together.

```cpp
#include <dacoexec/bwt.hpp>
#include <span>
#include <string_view>
#include <vector>

int main()
{
  std::string_view input = "banana";
  std::vector<std::byte> column(input.size()), restored(input.size());
  auto row = dacoexec::bwt::transform(std::as_bytes(std::span(input)), column);
  if (!row.has_value() || *row.value_if() != 3) { return 1; }
  std::vector<std::byte> scratch(dacoexec::bwt::workspace_size(input.size()));
  auto status = dacoexec::bwt::inverse(column, *row.value_if(), restored, scratch);
  return status.has_value() ? 0 : 1;
}
```

Check `status.has_value()` before using the restored bytes. Empty input
requires index zero. For nonempty columns the index must be smaller
than the column length. Invalid indices and oversized blocks return
`errc::invalid_argument`. See [storage and limits](docs/checked-utilities.md).
There is no sentinel, framing or integrity check. An in-range row can
produce different output if the column or row was corrupted.

For N borrowed input bytes the forward transform takes O(N log N) time.
Sorting uses three N-element arrays of 32-bit indices and a count array
of max(N, 256) such indices. In addition to the caller spans,
peak storage is 12N + 4 × max(N, 256)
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
auto restored = values | dv::decode::zigzag() | dv::encode::zigzag();
```

### Byte and block views

`views::bytes()` maps the supported byte input types to `std::byte` on
dereference. It preserves high bits and uses standard transform view semantics.
`views::blocks(n)` returns a checked adaptor. Zero gives
`errc::invalid_argument` before input is acquired. A valid adaptor yields
`std::vector<std::byte>` blocks of size n with a possibly shorter final
block. Empty input produces no blocks.

```cpp
#include <dacoexec/views.hpp>
#include <string_view>

int main()
{
  constexpr std::string_view input = "hello";
  auto const parts = dacoexec::views::blocks(2);
  auto const *split = parts.value_if();
  if (!split) { return 1; }
  std::size_t count = 0;
  for (auto const &block : input | *split) { count += block.size(); }
  return count == input.size() ? 0 : 1;
}
```

The view is single-pass. Iterators share a cursor. Each reference is valid until
advancing the cursor. Copy or move the vector to retain it.

`views::encode::mtf()` and `views::decode::mtf()` operate one byte at a
time with one permutation for the entire pass. Use the checked
block API to restore BWT columns before applying a byte adaptor.

### Integer and bit views

For integer streams, use the [integer readers](docs/integer.md) on a bounded
`bit_reader`. Gamma and Delta decode positive words. Golomb and Rice accept
zero as well. Limit unary prefixes with `integer::decode_limits`.

Signed input can be mapped lazily with `encode::zigzag()` and restored with
`decode::zigzag()`. These accept signed and unsigned integers respectively,
up to 64 bits, and yield `uint64_t` and `int64_t`. Both use transform
semantics. The inverse positive-domain mapping `integer::from_positive`
subtracts one and rejects zero.

`views::bits()` unpacks byte input as MSB-first bool bits. Include
`<dacoexec/bit.hpp>` for `bit_reader`, `bit_sequence` and `bit_writer`.
Call `reader.reset(bytes, valid_bits)` to borrow storage with an explicit
bit count. A writer accepts a mutable byte span or a native output iterator.
Check the result of each write and call `finish()` to flush the final byte
and obtain the zero padding count. Retain the valid bit count separately.
Use the [checked scalar or sequence writers](docs/integer.md) to encode
integers. For positive-domain codes, `integer::to_positive` adds one and
rejects UINT64_MAX with `numeric_overflow`.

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

For verified parallel decompression, supply a frame size and total output budget.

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

DHF1, DAC1 and DAN1 senders report codec diagnostics via `set_error(dacoexec::failure)`.
Host exceptions arrive as `std::exception_ptr`, and cancellation completes
stopped. Use `stdexec::upon_error` to inspect a failure before `sync_wait`.

ANS and arithmetic decoding dispatch on each frame tag.
Each lazy, single-use sender completes with the codec's public
`stream_statistics`. Writes stay in source
order; outstanding work drains on failure or cancellation. Earlier writes remain.
Lvalue sources, sink/ostream objects, output storage, and scheduler contexts must
outlive completion. Output iterator adapters are owned by the sender. The generic
ordered sender is private. The core target and umbrella never require stdexec.

## Snappy

Use [`<dacoexec/snappy.hpp>`](docs/snappy.md) for framed streams and
`<dacoexec/snappy_decoder.hpp>` for `snappy::decoder`. Each data chunk carries a masked CRC32C that is checked before delivery. The
C++ `snappy::encode_block` and `snappy::block_decoder` operations handle raw Snappy
blocks, including their unsigned length prefix.

## LZ4 frames

Use [`<dacoexec/lz4.hpp>`](docs/lz4.md) for framed `lz4::encode` and
`<dacoexec/lz4_decoder.hpp>` for `lz4::decoder`. The writer produces independent
blocks and a content checksum. The reader accepts linked blocks,
concatenated frames and skippable frames. Use `lz4::encode_block` and
`lz4::block_decoder` for raw blocks with externally supplied boundaries.

## bzip2 members

Use [`<dacoexec/bzip2.hpp>`](docs/bzip2.md) for `bzip2::encode` to write
one BZh member and `<dacoexec/bzip2_decoder.hpp>` for `bzip2::decoder` on concatenated
members. Each block reaches the caller
after its own CRC passes, before the final combined CRC check. The
decoder rejects legacy randomized blocks. Native BWT-RLE uses DBR1.

## gzip members

Use [`<dacoexec/gzip.hpp>`](docs/gzip.md) to write a deterministic gzip
member. Include `<dacoexec/gzip_decoder.hpp>` for `gzip::decoder`.
The output limit applies across all members. Each member stays provisional
until both CRC32 and size pass. The CLI publishes output only after
validating the last member and reaching EOF.

## zlib streams

Use [`<dacoexec/zlib.hpp>`](docs/zlib.md) to write a single RFC 1950 stream.
`<dacoexec/zlib_decoder.hpp>` supplies `zlib::decoder` for incremental reads.
The decoder rejects preset dictionaries and trailing data. Output remains
provisional through the Adler-32 check and EOF. The CLI publishes output
only after successful validation.

## Raw DEFLATE

Use `<dacoexec/deflate.hpp>` for one [RFC 1951](https://www.rfc-editor.org/rfc/rfc1951.html)
stream. The [native encoder](docs/encoding.md) compares fixed, stored and dynamic blocks at each
block boundary and breaks ties in that order. Both directions use raw bytes
without a zlib or gzip wrapper, preset dictionary or concatenated stream.
See [DEFLATE](docs/deflate.md) for block selection, memory bounds and zlib
interoperability.

```cpp
#include <array>
#include <dacoexec/deflate.hpp>
#include <dacoexec/deflate_decoder.hpp>

int main()
{
  constexpr std::array encoded{std::byte{0x73}, std::byte{4}, std::byte{0}};
  dacoexec::deflate::decoder decoder;
  std::array<std::byte, 1> output{};
  if (!decoder.reset({.max_output_bytes_ = output.size()}).has_value()) { return 1; }
  auto status = decoder.step(encoded, true, output, 128);
  return status.has_value() && *status.value_if() == dacoexec::step_status::done
         && output.front() == std::byte{'A'} ? 0 : 1;
}
```

This small fixed input fits in one call. For arbitrary inputs, follow the
[step loop](docs/rle.md) with `reset(limits)`. The DEFLATE family keeps
its history in the decoder. Place the decoder outside small stacks.
Raw output has no checksum. Only `done` signals structural completion
including EOF.

## CLI

Use [PNG](docs/png.md#cli), [QOI](docs/qoi.md#cli), [TIFF](docs/tiff.md#cli) or [GIF](docs/gif.md#cli) commands for packed raster rows, TIFF pages and GIF animations.
Use [ZIP](docs/zip.md#cli), [TAR](docs/tar.md#cli) or [7z](docs/seven_zip.md#cli) commands to create archives, list entries or read a single member by index.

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
dacoexec compress --algorithm zstd input.bin stream.zst
dacoexec decompress --format zstd --max-output-size 1048576 stream.zst restored-zstd.bin
dacoexec compress --algorithm lzma input.bin stream.lzma
dacoexec decompress --format lzma --max-output-size 1048576 stream.lzma restored-lzma.bin
dacoexec compress --algorithm lzma-raw input.bin raw.lzma1
dacoexec decompress --format lzma-raw --max-output-size 1048576 raw.lzma1 restored-lzma-raw.bin
dacoexec compress --algorithm lzma2 input.bin raw.lzma2
dacoexec decompress --format lzma2 --max-output-size 1048576 raw.lzma2 restored-lzma2.bin
dacoexec compress --algorithm xz input.bin stream.xz
dacoexec decompress --format xz --max-output-size 1048576 stream.xz restored-xz.bin
dacoexec compress --algorithm brotli input.bin stream.br
dacoexec decompress --format brotli --max-output-size 1048576 stream.br restored-br.bin
dacoexec compress --algorithm flac --channels 1 --bits-per-sample 8 input.bin stream.flac
dacoexec decompress --format flac --max-output-size 1048576 stream.flac restored-flac.bin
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
Zstandard accepts 1 through 131072 bytes per block (default 131072).
Use `--format zstd` explicitly. The output cap applies across all frames.
LZMA accepts 1 through 65536 bytes per input page (default 65536).
Use `lzma` for one .lzma file or `lzma-raw` for raw LZMA1 with an end marker,
an 8 MiB dictionary and lc/lp/pb of 3/0/2. Neither form carries a checksum.
Raw LZMA2 uses the same dictionary and page limits, with no checksum.
XZ writes CRC64 blocks of 1 through 1048576 bytes (default 1048576).
Use `--format xz` for one or more streams, up to 4096 blocks total and
an 8 MiB dictionary. See the [checks and filters](docs/xz.md).
Use `--format brotli` for one [RFC 7932 stream](docs/brotli.md).
The writer uses a 22-bit window and blocks of 1 through 65536 bytes
(default 65536). Brotli has no checksum.
Use `--format flac` to decode native [FLAC](docs/flac.md) to signed,
interleaved little-endian PCM. FLAC compression defaults to 16-bit
stereo at 44100 Hz and takes a block size in sample frames. The
example uses mono 8-bit PCM so any byte count is a complete input.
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
* [Native qualification](docs/codec-migration.md#native-qualification)
* [Docker](README_docker.md)

For [four interleaved rANS states](docs/rans4.md), select
`dacoexec::ans::entropy_coder::rans4` in `encode_options::coder_` or
`--algorithm rans4` in the CLI. Older DAN1 readers reject tag `03`.

The ANS facade also supports `dacoexec::ans::entropy_coder::tans` through
`encode_options::coder_`; the CLI accepts `--algorithm tans`. rANS remains the
default. See [tANS format and options](docs/tans.md) for table-log limits,
bitstream details, and compatibility with older DAN1 readers.

Arithmetic coding uses the DAC1 archive format and static or adaptive order-0
integer range coding, or fixed and context-adaptive binary arithmetic coding.
Use `<dacoexec/arithmetic_decoder.hpp>` for the
[verified step decoder](docs/dac1.md). Supply one frame of scratch.
Include `<dacoexec/arithmetic.hpp>` for [`arithmetic::encode`](docs/encoding.md).
`encode_options::coder_` defaults to `entropy_coder::static_range`.
Select `entropy_coder::adaptive_range` for a model updated after each byte,
with no transmitted frequency table. Select `entropy_coder::binary` for MSB-first
bit coding with one fixed binary model per frame. Select `entropy_coder::context_binary`
for 32 adaptive binary models selected by bit position and two-bit history,
with no transmitted model metadata. All models reset at frame boundaries.

```cpp
dacoexec::arithmetic::encode_options options{
    .block_size_ = 65536,
    .coder_ = dacoexec::arithmetic::entropy_coder::adaptive_range};
auto encoded = dacoexec::arithmetic::encode(source, sink, options);
if (auto const* stats = encoded.value_if();
    stats && stats->status_ == dacoexec::encode_status::complete) {
    // All frames and END were accepted by the sink.
}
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
