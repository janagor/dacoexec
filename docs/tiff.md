# TIFF pages

Use `<dacoexec/tiff/decoder.hpp>` for seekable reading and
`<dacoexec/tiff/encoder.hpp>` for writing. The [installed example](../test/fixtures/install_consumer/tiff_header.cpp)
writes and reads a one-pixel image. The wire formats follow the
[TIFF specification and technical notes](https://libtiff.gitlab.io/libtiff/specification/index.html)
and the [BigTIFF design](https://libtiff.gitlab.io/libtiff/specification/bigtiff.html).

## CLI

```sh
dacoexec tiff-create image.rgb page.tif --width 640 --height 480 --compression lzw --predictor
dacoexec tiff-list page.tif
dacoexec tiff-read page.tif copy.rgb --page 0 --max-output-size 921600
```

The example requires exactly 921,600 input bytes. Listing prints the zero-based
page number, width, height, channel count, bits per sample and compression tag
as tab-separated integers. Reading defaults to the first page. It checks all
main directories and only decodes the selected page. Creation loads one raster.
Use `--channels gray|gray-alpha|rgb|rgba` and `--depth` to change the default
RGB8 layout. Compression choices are `raw` (default), `packbits`, `lzw` and
`deflate`. Set `--rows` to change the strip height or add `--tile-width` to
select tiles. Optional flags include `--big-endian`, `--bigtiff`, `--planar`,
`--white-zero` and `--predictor`. Both file-producing commands support
`--max-output-size` and use temporary publication. Replacing a different
existing file requires `--force`.

## Supported profiles

Both directions handle single and multiple pages, classic and BigTIFF,
little and big endian, strips and tiles, and chunky and separate planes.
The library uses the [shared image layout](../include/dacoexec/image.hpp).
Its rasters are interleaved unsigned samples in top-left row order.

| Channel order | Bits per sample |
| --- | --- |
| Gray | 1, 2, 4, 8, 16 |
| Gray with alpha, RGB, RGBA | 8, 16 |

Alpha is unassociated. Each sample has the same depth. Sub-byte samples
occupy high bits first, with unused trailing bits cleared on decode.
16-bit raster samples are big endian in memory for either file byte order.
White-is-zero grayscale inverts only the gray channel. Tile dimensions
must be positive multiples of 16. The decoder removes edge padding.

| Compression tag | Method | Integrity check |
| --- | --- | --- |
| 1 | Uncompressed | Exact length |
| 32773 | PackBits | Packet and row boundaries |
| 5 | TIFF LZW with MSB-first codes and early width changes | Initial clear, end code and exact expanded length |
| 8 and 32946 | Independent [zlib streams](zlib.md) | Adler-32 and exact expanded length |

Predictor 2 uses horizontal differences of 8-bit or 16-bit samples with
LZW or Deflate. The reader accepts known TIFF field types and skips
unrecognized tags after validating their declared ranges and charging their
metadata. Directory tags must be unique and increasing. Both classic and
BigTIFF readers accept even directory and external field offsets for
compatibility with libtiff. BigTIFF output uses eight-byte alignment there.

The supported profile excludes palettes, signed and floating point samples,
associated alpha, alternate orientations and fill orders, JPEG, fax and
old-style LZW. The index follows the main directory chain only. It does
not traverse SubIFDs, preserve ancillary tags or perform color management.

## Reading

Keep the source immutable throughout indexing and decoding.
`archive::memory_source` adapts a byte span. A custom [range source](zip.md#reading)
accepts an absolute byte offset and a writable span and may return short reads.
Indexing visits each directory, checks cycles and validates all strip or tile
offsets and byte counts. Listing leaves compressed contents unverified.

```cpp
#include <dacoexec/tiff.hpp>
#include <span>
#include <vector>

bool decode_first(std::span<std::byte const> file, std::vector<std::byte>& pixels) {
    using namespace dacoexec;
    archive::memory_source source{file};
    tiff::index index;
    tiff::page first;
    tiff::limits limits{.max_output_bytes_ = 16U << 20};
    if (!index.reset(file.size(), limits).has_value()) return false;
    for (;;) {
        auto next = index.step(source, 128);
        if (!next.has_value()) return false;
        if (*next.value_if() == tiff::index_status::done) break;
        if (*next.value_if() == tiff::index_status::page && index.current().index() == 0)
            first = index.current();
    }

    std::vector<std::byte> scratch(first.workspace_size());
    std::vector<std::byte> result(first.pixel_bytes());
    tiff::decoder reader;
    if (!reader.reset(first, limits, scratch).has_value()) return false;
    auto output = std::span(result);
    for (;;) {
        auto step = reader.step(source, output, 128);
        if (!step.has_value()) return false;
        output = output.subspan(reader.progress().written_);
        if (*step.value_if() == step_status::done) break;
    }
    pixels.swap(result);
    return true;
}
```

Copy `index.current()` before advancing the index. The page carries checked
geometry, source extent and array locations. `info().layout_` describes the
decoded raster. Index and decoder retain fixed internal state and allocate
nothing. Supply exactly `page.workspace_size()` bytes or more, disjoint
from the immutable source and output, until completion or reset. Scratch
holds one padded block and one band of visible rows, even with separate
planes. Increasing page height at a fixed strip height leaves scratch
unchanged once a whole strip fits.

A positive work quota bounds each step. A unit handles a range read,
metadata operation, compression unit, up to 256 samples of layout conversion
or a bounded output copy. Retry after `yielded` or `need_output`, consuming
`progress().written_` each time. Cancellation and failure end the operation
until reset. Treat output as provisional until completion.

Input counts and logical bits cover selected payload bytes in decode order,
excluding directory reads. Errors with locations use absolute file bits.
`decoded_bytes_` advances for each assembled band. `verified_bytes_` counts
only bands protected by zlib checks. `frames_` reaches one when the last
output byte has been delivered.

## Writing

```cpp
bool write_pages(std::span<dacoexec::image::view const> pages,
                 std::vector<std::byte>& file) {
    using namespace dacoexec;
    std::vector<std::byte> pending;
    auto sink = [&](std::span<std::byte const> bytes) -> write_result {
        pending.insert(pending.end(), bytes.begin(), bytes.end());
        return {.accepted_ = bytes.size()};
    };
    tiff::encode_options options{.bigtiff_ = true,
        .compression_ = tiff::compression::deflate,
        .rows_ = 16, .tile_width_ = 32, .predictor_ = true};
    auto encoded = tiff::encode(pages, sink, options);
    if (!encoded.has_value() || encoded.value_if()->status_ != encode_status::complete)
        return false;
    file.swap(pending);
    return true;
}
```

Pass a single `image::view` or a nonempty span of views. Different pages can
have different layouts. Pixel storage must remain valid and unchanged until
the call returns. Input strides may include padding. The writer copies the
views, stages one page directory and holds one raw and one compressed
block plus codec workspace. It measures compressed blocks before encoding
them a second time for a nonseekable sink. Choose BigTIFF before writing
if 32-bit offsets could overflow. Defaults are little-endian classic TIFF,
uncompressed, 64 rows per strip.

Only a complete [encoding result](encoding.md) certifies the file.
`blocks_` counts accepted strips or tiles and `frames_` counts complete pages.
`input_bytes_` counts visible raster bytes in accepted blocks, excluding
stride and tile padding. A short write fails. A stop request can leave an
incomplete prefix. Writer allocations and host callbacks can throw.

## Limits

| Field | Default | Scope |
| --- | --- | --- |
| `image_` | Each dimension up to 2²⁰, at most 2²⁸ pixels | Per page |
| `max_input_bytes_` | 64-bit maximum | Read file size and separately each page's summed payload lengths, or total visible input bytes on write |
| `max_output_bytes_` | 64-bit maximum | Each decoded raster or total encoded file |
| `max_metadata_bytes_` | 64-bit maximum | Cumulative header, directories and external fields |
| `max_expanded_bytes_` | 64-bit maximum | Per page including tile padding |
| `max_workspace_bytes_` | 256 MiB | Required decoder scratch per page, also checked on write |
| `max_pages_` | 1,024 | Main directory chain, hard maximum |
| `max_tags_` | 4,096 | Total directory fields |
| `max_blocks_` | 1,048,576 | Per page including all planes |

The decoder checks its own limits again for the selected page and metadata
through that page. It re-reads the block ranges instead of retaining a
complete table. Scratch limits do not bound host allocation overhead,
encoded buffers or the caller's raster.
