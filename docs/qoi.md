# QOI images

Include `<dacoexec/qoi/decoder.hpp>` for incremental decoding and
`<dacoexec/qoi/encoder.hpp>` for native writing. The [installed example](../test/fixtures/install_consumer/qoi_header.cpp)
encodes an RGBA8 pixel to memory and verifies the decoded samples.

## CLI

```sh
dacoexec qoi-create photo.rgb photo.qoi --width 640 --height 480 --channels rgb
dacoexec qoi-read photo.qoi copy.rgb --max-output-size 921600
dacoexec qoi-read photo.qoi copy.rgba --channels rgba
```

The example requires exactly 921,600 input bytes in tightly packed RGB8
rows. Use `--channels rgba` when creating an image with straight alpha.
Creation defaults to RGB and sRGB with linear alpha. Use
`--colorspace linear` for all-linear samples. The tag is metadata only.
Both commands use a temporary file until successful completion, honor
`--max-output-size` and require `--force` to replace an existing file.
Creation loads the complete input raster. Reading streams output pages.

## Reading

Use `qoi::inspect(prefix, limits, requested)` to check the first
`qoi::header_bytes` (14) bytes before allocating output. Its `header`
contains the requested packed `layout_`, source channel order,
`colorspace_` and `pixel_bytes_`. The decoder also provides these
through `info()` once it has read the header.

1. Call `qoi::decoder::reset(limits, requested)`. The default
   `qoi::output::source` selects RGB8 or RGBA8 from the header.
   `qoi::output::rgb` discards alpha only at delivery.
   `qoi::output::rgba` emits the complete RGBA state even for an RGB
   header. The CLI's optional read-side `--channels` makes the same choice.
2. Feed the complete file, including the header, through
   `step(input, final, output, work)`. Follow the
   [strict protocol](strict-decoding.md). Advance the input by
   `progress().consumed_` and collect its `written_` output bytes.
   Output pages may end inside a pixel. An empty page can return
   `need_output`. A work unit consumes a bounded field or opcode,
   delivers at most one pixel, or checks EOF. Use positive work.
3. Require `step_status::done` before publishing. The decoder reserves
   the complete packed size when it accepts the header. Each opcode
   advances `decoded_bytes_` by its decoded pixel count in the requested
   layout. `delivered_bytes_` tracks the subset already copied out.
   `verified_bytes_` advances only after the exact count, eight-byte end
   marker and EOF. Failures with offsets identify the offending field or
   first missing bit. Call `reset` to reuse after failure or `cancel()`.

The fixed decoder state contains the previous pixel, a 64-entry RGBA
cache, a partial field and a pending run. It requires no caller scratch,
heap allocation or complete image buffer. The initial pixel is opaque
black and the initial cache contains transparent black. Runs can cross
row boundaries. The RGB literal and modular deltas preserve alpha.
A trailing byte or second image is rejected. QOI provides no checksum.
Well-formed damage to a sample can go undetected.

## Writing

Pass a borrowed [raster view](png.md#samples-and-layout) to
`qoi::encode(view, sink, options, stop)`. Use RGB8 or RGBA8, a valid
byte stride and an empty palette. The writer copies the descriptor and
borrows the original pixel storage through the call. Keep those bytes
valid and unchanged. Set `options.colorspace_` to
`qoi::colorspace::srgb` or `qoi::colorspace::linear`.

The writer emits runs of at most 62 pixels. For a changed pixel it prefers
a cache hit, then DIFF or LUMA when representable, then RGB or RGBA
literals. Cache entries include alpha, and a collision replaces the old
entry. Neither direction resets its cache at a row boundary. All six
opcode families are supported.

The writer needs fixed storage and a nonseekable [encoder sink](encoding.md).
Check both the result and `encode_status::complete`. On cancellation,
statistics include input samples already read, excluding row padding,
and only bytes accepted by the sink. A failed or cancelled write can
leave an incomplete prefix. `blocks_` counts complete opcodes.

## Limits

`qoi::limits::image_` defaults to 1,048,576 per dimension and
268,435,456 pixels. It also bounds stride. Image geometry is checked
before reading or writing samples. Input and output limits otherwise
default to the maximum 64-bit count. On decode they bound the full file
and the requested tightly packed sample size. On encode they bound the
packed sample count in bytes and the complete file including framing.
The fixed codec state needs no workspace limit.

See the [QOI specification](https://qoiformat.org/qoi-specification.pdf)
and [reference checks](../test/interop/README.md#qoi).
