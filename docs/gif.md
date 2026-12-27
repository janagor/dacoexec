# GIF

Decode [GIF87a and GIF89a](https://www.w3.org/Graphics/GIF/spec-gif89a.txt)
and write GIF89a indexed images or animations. Both directions support
global and local palettes, transparent indices, rectangles, four-pass
interlace and graphics control. The caller supplies indexed pixels and
a palette for encoding. Color quantization is outside this API.

## CLI

```sh
dacoexec gif-create frame.idx still.gif --palette colors.rgb --width 128 --height 64
dacoexec gif-create sequence.idx motion.gif --palette colors.rgb --width 128 --height 64 --delay 12 --loop 0 --transparent 0 --disposal 2 --interlace
dacoexec gif-read motion.gif frames.rgba --timing --max-frames 120 --max-output-size 3932160
```

Each input frame has one byte per palette index in packed row order.
The palette file contains 1 to 256 RGB8 triples. The CLI derives the
frame count from the exact input length and writes full-screen frames
with common settings. `--sub-block-size` accepts 1 through 255. The
default is 255. The CLI limits indexed input to 2²⁸ bytes and 10,000
frames. Specify smaller limits with `--max-frames` or restrict encoded
file size with `--max-output-size`.

Reading produces consecutive packed RGBA8 canvases in display order.
`--timing` prints one tab-separated line per frame with zero-based
index, delay in centiseconds and disposal number. It does not sleep or
repeat frames. The CLI caps canvas and restoration workspace together
at 256 MiB. Both commands publish output files only after successful
completion and flush. Use `--force` to replace an existing destination.

## Reading

Include `<dacoexec/gif/decoder.hpp>`. Inspect the first `gif::header_bytes`
bytes to obtain logical dimensions, palette size, background index,
pixel aspect and required canvas size. Supply writable storage to
`reset`. The decoder performs no allocations. The following example
keeps the input in memory and forwards provisional RGBA bytes to a
callback. Publish those bytes only when the function succeeds.

```cpp
#include <dacoexec/gif/decoder.hpp>
#include <algorithm>
#include <array>
#include <span>
#include <vector>

auto decode_gif(std::span<std::byte const> file, auto accept)
    -> dacoexec::result<dacoexec::gif::info>
{
    namespace gif = dacoexec::gif;
    using result = dacoexec::result<gif::info>;
    gif::limits limits{.max_output_bytes_ = 64U << 20U,
                       .max_workspace_bytes_ = 32U << 20U};
    auto screen = gif::inspect(file, limits);
    if (!screen.has_value()) return screen;
    auto size = screen.value_if()->canvas_bytes_;
    std::vector<std::byte> canvas(size);
    std::vector<std::byte> previous(std::min(size, limits.max_workspace_bytes_ - size));
    gif::decoder decoder;
    auto reset = decoder.reset(limits, canvas, previous);
    if (auto error = reset.error_if()) return result::fail(*error);
    std::array<std::byte, 4096> page{};
    for (;;) {
        auto step = decoder.step(file, true, page, 128);
        auto progress = decoder.progress();
        file = file.subspan(progress.consumed_);
        if (auto error = step.error_if()) return result::fail(*error);
        accept(std::span(page).first(progress.written_));
        if (*step.value_if() == gif::status::frame) {
            auto frame = decoder.current();
            // The complete canvas is visible here, before disposal.
            (void)frame.control_.delay_cs_;
        }
        if (*step.value_if() == gif::status::done)
            return result::success(decoder.screen());
    }
}
```

The canvas and optional previous-region span require byte alignment.
Keep them live, writable and disjoint from one another and from the
input and output spans until termination or another reset. Only disposal
3 needs previous-region storage. Supply four bytes per pixel in the
largest such rectangle, or a full second canvas if unknown.

Each call consumes at most the positive work quota. Retain the unused
input suffix on every return. Refill on `need_input`, provide writable
space on `need_output`, resume on `yielded` and preserve the remaining
input length after setting `final`. At `frame`, the complete composited
canvas has been delivered. Inspect `current()` for the rectangle,
interlace flag, active palette size, transparency, disposal and delay.
Copy the canvas before advancing if it is needed later. `screen().repeats_`
reports the Netscape or ANIMEXTS repeat count when present. Zero means
indefinite playback and an absent value leaves playback to the host.

- The initial canvas uses the global background color. A transparent
  first frame or a missing global palette starts on transparent black.
  A transparent index preserves the pixel already on the canvas.
- Disposal 0 (unspecified) and 1 retain the composited pixels. Disposal
  2 clears just the rectangle to the logical background, or transparent
  black for a transparent frame or missing global palette. Disposal 3
  restores the saved region.
- The decoder reserves a full RGBA canvas at each descriptor. A complete
  LZW image and terminator advance decoded bytes. Output can drain over
  multiple calls. Only the trailer and physical EOF advance verified
  bytes. GIF has no payload checksum. Cancellation and errors require a
  reset before reuse. Diagnostics count physical bits across sub-blocks.

## Writing

Include `<dacoexec/gif/encoder.hpp>`. `gif::encode(image::view, sink)` writes a
single full-screen image using the supplied palette. For animations,
pass a logical screen and a span of frames. An empty frame palette uses
the global table. A nonempty one overrides it for that frame.

```cpp
#include <dacoexec/gif/encoder.hpp>
#include <array>

auto encode_gif(dacoexec::encode_sink auto &sink) {
    namespace gif = dacoexec::gif;
    namespace image = dacoexec::image;
    std::array colors{image::rgba8{}, image::rgba8{.green_ = 255}};
    std::array a{std::byte{1}, std::byte{0}};
    std::array b{std::byte{0}, std::byte{1}};
    image::layout layout{.width_ = 2, .height_ = 1, .order_ = image::order::indexed};
    gif::screen screen{.width_ = 2, .height_ = 1, .palette_ = colors, .repeats_ = 0};
    std::array frames{
        gif::frame{.raster_ = {layout, a, {}}, .control_ = {.delay_cs_ = 20}},
        gif::frame{.raster_ = {layout, b, {}}, .control_ = {.delay_cs_ = 30}}
    };
    return gif::encode(screen, frames, sink);
}
```

Use indexed8 rows and optional byte stride. A palette may have one
fully transparent entry. Set `control_.transparent_` to select an opaque
entry as transparent or to confirm that same transparent entry.
Partial alpha, conflicting transparency and out-of-range indices fail.
Tables are padded to the next power of two. Keep frame descriptors,
pixels and palettes live and unchanged throughout encoding.

The native writer allocates at most 4096 dictionary slots per image
and streams through bounded sub-blocks. Allocation failures may
propagate. A short write is terminal. Only `encode_status::complete`
certifies the output. Statistics count consumed indices excluding row
padding, accepted wire bytes and finished frames. A stop request while
accepting the image terminator counts that frame and cancels before the
next frame or trailer. Accepting the trailer completes the file even if
the sink requests a stop during that write.

## Limits and wire rules

`gif::limits` bounds geometry via `image::limits`, total frames (10,000
by default), metadata (64 MiB by default), workspace, input and output.
The decoder counts physical input and cumulative RGBA output. The writer
counts source indices and physical output. Metadata includes headers,
palettes, extensions, block lengths, terminators and trailer. Workspace
covers the logical canvas and the active saved rectangle for reading.
Writing checks the logical canvas size without allocating a canvas.
On Linux x86-64 with Clang 22.1.5 the decoder occupies 31,408 bytes
in addition to caller storage.

GIF uses the shared [DLW1](lzw.md) prefix chains and greedy parser.
Minimum code sizes 2 through 8 select the literal range. GIF reserves
clear and end codes, packs least-significant bits first, grows to 12
bits and permits dictionary clears at any point. At saturation the
table stays usable until a clear or the next image. Comment and unknown
extension payloads are skipped by bounded sub-block length. Plain text
rendering and interactive user-input controls are unsupported.

See [independent tests and seed generation](../test/interop/README.md#gif).
