# Zstandard frames

The [RFC 8878](https://www.rfc-editor.org/rfc/rfc8878.html) profile
reads standard and skippable frames and writes standard frames. The
library has no dependency on libzstd.

| Direction | Supported features |
| --- | --- |
| Read | Concatenation, skippable metadata, optional content size and checksum, single-segment and explicit windows |
| Read blocks | Raw, RLE and compressed blocks, direct and FSE-coded Huffman weights, single or four literal streams, all sequence table modes and repeat offsets |
| Write | One frame of unknown content size with a 128 KiB window and optional checksum |
| Write blocks | Raw fallback, RLE, greedy matches across the preceding block, predefined FSE sequences and raw, RLE or direct Huffman literals |

External dictionaries are a follow-up. A nonzero dictionary ID fails
with `unsupported_coder` and `field::dictionary`. An omitted or zero
ID always selects empty initial history. The largest supported offset
code is 31. Offsets also have to fit the frame window and the already
decoded history.

## CLI

```sh
dacoexec compress --algorithm zstd --block-size 131072 input.bin file.zst
dacoexec decompress --format zstd --max-output-size 1048576 file.zst output.bin
```

The CLI enables the frame checksum, limits the decoder window to 8 MiB
and caps output cumulatively across all frames. Set `--force` to replace
an existing destination after successful completion and flush.

## Reading

Include `<dacoexec/zstd/decoder.hpp>`. This example accepts an in-memory
file and forwards provisional output to a callback. Keep any published
file private until completion.

```cpp
#include <dacoexec/zstd/decoder.hpp>
#include <array>
#include <span>
#include <vector>

auto decode_zstd(std::span<std::byte const> file, auto accept)
    -> dacoexec::result<dacoexec::step_status>
{
    namespace zstd = dacoexec::zstd;
    using status = dacoexec::step_status;
    zstd::limits limits{.max_output_bytes_ = 64ULL << 20U,
                        .max_window_bytes_ = 8U << 20U};
    zstd::decoder stream;
    std::vector<std::byte> scratch(stream.workspace_size(limits));
    auto started = stream.reset(limits, scratch);
    if (auto error = started.error_if())
        return dacoexec::result<status>::fail(*error);
    std::array<std::byte, 4096> page{};
    for (;;) {
        auto step = stream.step(file, true, page, 64);
        auto progress = stream.progress();
        file = file.subspan(progress.consumed_);
        if (step.error_if()) return step;
        accept(std::span(page).first(progress.written_));
        if (*step.value_if() == status::done) return step;
    }
}
```

For streaming sources, retain each unused input suffix, refill on
`need_input` and provide writable output on `need_output`. Resume after
`yielded`. The final input length can only shrink by the last reported
consumption. Follow the [strict decoder protocol](strict-decoding.md).
Use a positive work quota. Errors and cancellation require a reset.

### Storage and limits

- Call `workspace_size(limits)` with the same limits used for reset.
  For window cap W, the size in bytes is W + 2 × min(W, 131072). One
  page holds the block, one holds regenerated literals and W bytes form
  the history ring. Caller storage needs only byte alignment. Keep it
  writable, live and disjoint from input and output through the session.
  The decoder performs no allocations. It occupies 18,360 bytes on
  Linux x86-64 with Clang 22.1.5, plus transient stack for entropy tables.
- Arithmetic overflow returns zero from the size query and
  `numeric_overflow` on reset. A zero window cap is valid for skippable
  frames and empty single-segment frames.
- The window cap is checked before using history. Compressed and
  regenerated blocks must each fit min(frame window, 131072). A
  sequence reserves its complete literals and match before emission.
  History, repeat offsets and entropy tables survive between blocks
  and reset at each standard frame.
- The default metadata limit is 64 MiB of skippable payload bytes.
  Frame counts include skippable frames. Block counts include empty
  final blocks. Input, output, frame and block limits default to
  `UINT64_MAX` and apply to the entire stream.
- A work unit processes a bounded field or table set, one sequence,
  up to 256 literals, or a copy, skip or drain of up to 4096 bytes.
  No caller input or output page is retained across calls.
- `reserved_bytes_`, `decoded_bytes_` and `delivered_bytes_` track
  distinct stages. A checksummed frame verifies its plaintext after
  exact content-size validation and comparison of the low 32 bits of
  XXH64 with seed zero. A contiguous verified prefix cannot cross any
  unchecked plaintext. A complete unchecked frame can still succeed.
  Framing failures identify field starts when known. Truncation
  identifies the first missing bit. Entropy errors may omit the offset.

## Writing

Use `<dacoexec/zstd/encoder.hpp>` with the [native callbacks](encoding.md).
The source can signal EOF with the last input bytes or on a separate
read. The encoder reads one byte ahead to identify the final block.
It emits an empty final block for empty input.

```cpp
#include <dacoexec/zstd/encoder.hpp>

auto encode_zstd(dacoexec::encode_source auto &read,
                 dacoexec::encode_sink auto &write)
{
    return dacoexec::zstd::encode(read, write,
        {.block_size_ = 65536, .max_input_bytes_ = 16ULL << 20U,
         .max_output_bytes_ = 17ULL << 20U, .checksum_ = true});
}
```

Block sizes range from 1 to 131072 bytes. The default is 131072.
The checksum is enabled by default. The writer uses the existing LZ77
matcher and one preceding block of history. For literal bytes below
128 it can use a direct equal-length Huffman table. It compares the
candidate size to raw storage before selecting compressed mode.
Native allocation and callback exceptions can propagate. A short write
is terminal. An optional fourth argument supplies a stop token checked
between reads and at block boundaries. Publish only after successful
`encode_status::complete`.

See the [installed round trip](../test/fixtures/install_consumer/zstd_header.cpp)
and [independent fixture instructions](../test/interop/README.md#zstandard).
