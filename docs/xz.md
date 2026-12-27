# Raw LZMA2 and XZ

Use `lzma2` for one raw stream with an externally selected dictionary
or `xz` for a file with stream headers, checked block descriptors,
an index and a footer. Both reuse the [LZMA1](lzma.md) probability
model, range coder, match history and greedy parser. The wire references
are the [XZ specification](https://tukaani.org/xz/xz-file-format.txt)
and [LZMA SDK](https://www.7-zip.org/sdk.html).

| Feature | Read | Write |
| --- | --- | --- |
| Raw LZMA2 | Compressed chunks through 2 MiB plain and 64 KiB packed, stored chunks through 64 KiB | Plain pages of 1–65536 bytes, stored fallback when compression would not save space |
| LZMA2 properties | lc + lp ≤ 4 and pb ≤ 4, with state and property changes at chunk boundaries | Same limits, one property set per call |
| XZ framing | Concatenated streams, zero padding in multiples of four, optional block sizes | One stream, explicit sizes, blocks of 1–1048576 bytes |
| XZ block integrity | None, CRC32 or CRC64/XZ | Same, CRC64 by default |
| XZ filters | Optional ARM or PowerPC, then optional Delta, then LZMA2 | Same, LZMA2 alone by default |

ARM here means little-endian 32-bit ARM instructions. PowerPC uses
big-endian words. Both permit an initial address divisible by four.
Delta supports distances 1–256. All filter states restart at each block.
The decoder rejects other filter orders, x86, ARM Thumb, ARM64, other BCJ
variants, SHA-256 and unknown check IDs with `unsupported_coder`.
The raw interface has no external preset-dictionary input.

## CLI

```sh
dacoexec compress --algorithm lzma2 input.bin raw.lzma2
dacoexec decompress --format lzma2 --max-output-size 1048576 raw.lzma2 restored.bin
dacoexec compress --algorithm xz input.bin file.xz
dacoexec decompress --format xz --max-output-size 1048576 file.xz restored-xz.bin
```

Select both profiles explicitly. CLI writing uses an 8 MiB dictionary,
lc/lp/pb of 3/0/2 and solid chunks. The raw reader uses that dictionary
size. The XZ reader accepts up to 8 MiB per dictionary and 4096 blocks
across the entire file. The output cap applies across all streams.
`--block-size` selects the raw chunk or XZ block size. Both default to
the maximum in the table.

## Reading

Include `<dacoexec/xz/decoder.hpp>` or `<dacoexec/lzma2/decoder.hpp>`.
Both support the [strict protocol](strict-decoding.md). This example
keeps output private until the decoder has consumed the entire file.

```cpp
#include <dacoexec/xz/decoder.hpp>
#include <dacoexec/lzma2/decoder.hpp>
#include <array>
#include <span>
#include <vector>

template<class Decoder>
bool read_stream(std::span<std::byte const> input,
                 typename Decoder::limits_type limits,
                 std::vector<std::byte>& destination) {
    Decoder decoder;
    std::vector<std::byte> scratch(decoder.workspace_size(limits));
    if (!decoder.reset(limits, scratch).has_value()) return false;
    std::vector<std::byte> plain;
    std::array<std::byte, 4096> page{};
    for (;;) {
        auto result = decoder.step(input, true, page, 128);
        if (!result.has_value()) return false;
        auto progress = decoder.progress();
        input = input.subspan(progress.consumed_);
        auto part = std::span(page).first(progress.written_);
        plain.insert(plain.end(), part.begin(), part.end());
        if (progress.complete_) {
            destination.swap(plain);
            return true;
        }
    }
}

bool read_file(std::span<std::byte const> file, bool raw,
               std::vector<std::byte>& output) {
    using namespace dacoexec;
    if (raw) return read_stream<lzma2::decoder>(
        file, {.max_output_bytes_ = 1U << 20U, .dictionary_size_ = 4096}, output);
    return read_stream<xz::decoder>(
        file, {.max_output_bytes_ = 1U << 20U, .max_records_ = 32}, output);
}
```

- Set `max_input_bytes_`, `max_output_bytes_` and `max_chunks_` to
  limit wire bytes, plaintext and nonzero LZMA2 controls. XZ also has
  `max_streams_` and `max_metadata_bytes_`. Metadata includes every
  byte outside the raw LZMA2 streams, including block checks and padding.
  These limits default to `UINT64_MAX`. XZ also enforces a 63-bit
  plaintext ceiling across the entire file.
- Raw scratch takes `dictionary_size_` plus 28268 bytes for probabilities.
  XZ takes `max_dictionary_bytes_` plus the same table and 16 bytes per
  allowed record. The defaults are 8 MiB and 4096 records. The record
  count limit applies across all streams. Dictionary sizes start at
  4096 bytes. A zero workspace query indicates an invalid limit or
  size overflow. Supply the same options to `reset`. Scratch needs byte
  alignment and must remain exclusively available until the session ends.
- One step can pause during table initialization, range normalization,
  a match, filter processing or index validation. The XZ decoder retains
  one transfer page and at most three bytes of an unfinished instruction.
  A declared compressed extent bounds the nested decoder, including its
  end control. With no extent the decoder stops exactly at that control.
- The complete plain size of each LZMA2 chunk is reserved before expansion.
  Raw `blocks_` counts completed chunks. XZ `blocks_` counts completed
  blocks and `frames_` counts streams whose footer passed. Raw output has
  no checksum. XZ advances `verified_bytes_` only across a contiguous
  prefix of checked plaintext. Even that prefix is provisional until the
  block records, index CRC, backward size, flags, footer and EOF pass.

## Writing

Use the [native encoding callbacks](encoding.md). Both writers accept
a stop token and allocate bounded working storage. This example writes
a single CRC32 stream with a two-byte Delta predictor.

```cpp
#include <dacoexec/xz/encoder.hpp>
#include <dacoexec/lzma2/encoder.hpp>

auto compress_pages(dacoexec::encode_source auto& source,
                    dacoexec::encode_sink auto& sink, bool raw) {
    using namespace dacoexec;
    if (raw) return lzma2::encode(source, sink, {
        .properties_ = {.dictionary_size_ = 4096},
        .reset_ = lzma2::reset_policy::independent});
    return xz::encode(source, sink, {
        .block_size_ = 262144, .chunk_size_ = 32768, .max_records_ = 32,
        .check_ = xz::check::crc32, .filters_ = {.delta_distance_ = 2}});
}
```

The raw writer takes `block_size_` for its chunk size. XZ takes
`chunk_size_` separately, default 65536. The parser searches up to
64 KiB of history. XZ rounds the advertised dictionary size up to the
next representable value. Compressed chunks restart the range interval
and never contain an LZMA1 end marker. The zero control terminates the
raw stream, including empty input.

| `lzma2::reset_policy` | Behavior within one raw stream or XZ block |
| --- | --- |
| `solid` | Retain history and model between compressed chunks |
| `reset_state` | Retain history and restart probability and repeat state |
| `independent` | Reset history and all model state at each chunk |

A stored chunk updates history. A stored chunk with control 02 can
preserve an existing model for the next compressed chunk. The writer
restarts that model after a stored fallback because the discarded
compression attempt has already changed it. The XZ writer stores index
records under `max_records_` and rejects the first excess block before
writing it. A short write stops later output. Check both the result
and `encode_status::complete` before publishing. See the
[interoperability checks](../test/interop/README.md) for reproduction.
