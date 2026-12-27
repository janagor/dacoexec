# Static PNG images

Use `<dacoexec/png/decoder.hpp>` for incremental reading and
`<dacoexec/png/encoder.hpp>` for writing. The [installed example](../test/fixtures/install_consumer/png_header.cpp)
encodes a one-pixel RGBA image to a byte vector, checks the header,
allocates the exact scratch size and decodes the original samples.

## CLI

```sh
dacoexec png-create photo.rgb photo.png --width 640 --height 480 --channels rgb
dacoexec png-read photo.png copy.rgb --max-output-size 921600
```

The example requires exactly 921,600 input bytes. Use `--channels` with
`gray`, `gray-alpha`, `rgb` (default) or `rgba`. Creation also accepts
`--depth` (default 8), `--filter` (0 through 4), `--chunk-size` for the
maximum IDAT payload and `--interlace` for Adam7. Both commands honor
`--max-output-size` and use temporary publication. An existing output
requires `--force`. The workspace cap in the CLI is 256 MiB in addition
to fixed codec state. Creation also loads the complete input raster.

Reading returns tightly packed rows in source order and depth. Indexed
images produce **indices**. To obtain the palette or a transparency key,
or to create indexed images, use the public C++ API.

## Samples and layout

| Channel order | Bits per sample, read and write |
| --- | --- |
| `image::order::gray` | 1, 2, 4, 8, 16 |
| `image::order::indexed` | 1, 2, 4, 8 |
| `image::order::gray_alpha`, `rgb`, `rgba` | 8, 16 |

Both directions support a single static image, all five row filters,
ordinary rows and Adam7. Samples are unsigned and interleaved, with
straight alpha. The first pixel of a packed row occupies its high bits.
Ignore unused low bits in the last byte. Each 16-bit sample is big endian.
There is no gamma adjustment, color management or automatic channel
conversion. APNG and unknown critical chunks report an unsupported
feature. Ancillary chunks other than tRNS are checked for length, type,
budget and CRC, then skipped. Their payload semantics are outside this
profile.

`<dacoexec/image.hpp>` defines `image::layout` and `image::measure`.
A byte stride of zero means tight packing. The checked `geometry` gives
the packed row size, actual stride and minimum span extent, excluding
padding after the last row. Input padding between rows is ignored.
A borrowed `image::view` holds the layout, pixel span and an optional
span of RGBA8 palette entries. The writer copies this descriptor before
calling the sink. Rebinding the original view leaves the current image
unchanged. Keep the original pixel and palette storage valid and
unmodified throughout encoding.

## Reading

1. Call `png::inspect(prefix, limits)` with the first `png::header_bytes`
   (33) bytes. This checks the signature and IHDR, including CRC, and
   reports the packed layout, pixel count in bytes and scratch requirement.
2. Supply `header.workspace_bytes_` bytes to `decoder.reset(limits, scratch)`.
   Scratch can contain arbitrary values and needs only byte alignment.
   Keep it alive, unmodified and disjoint from all pages until completion,
   failure or cancellation. The size is twice the packed row size plus
   one filter byte. Adam7 additionally needs a full packed image in
   scratch to scatter pass samples into row order.
3. Replay the prefix. Call `decoder.step(input, final, output, work)`
   following the [strict protocol](strict-decoding.md). Advance by
   `progress().consumed_` and collect `progress().written_` each time.
   Keep all bytes provisional until `step_status::done`. One unit of
   work covers a bounded framing operation, a bounded row slice or a
   single unit of the nested decoder. A row can span several output
   pages. `decoded_bytes_` counts reconstructed rows, or the full Adam7
   canvas once its last pass completes. `delivered_bytes_` counts only bytes
   copied to the caller. Empty output may return `need_output`. Work must be positive.
4. On completion `info()` describes the raster. `palette()` borrows
   decoder storage through the next reset, including alpha from tRNS.
   For transparent gray and RGB samples use `transparency_key()`.
   A gray key occupies `red_or_gray_`. On failure or `cancel()`, discard
   provisional samples and reset before reuse.

One zlib decoder receives all adjacent IDAT payloads. Each chunk has
its own CRC32 over type and data. Success requires exact scanline sizes,
valid filter bytes, the zlib Adler-32, all chunk CRCs, IEND and EOF.
Only then does `verified_bytes_` advance. PNG framing offsets refer to the
physical file at the start of the offending field or the first missing bit.
A nested failure in `zlib_error()` uses the concatenated
IDAT stream, excluding chunk framing. The outer error omits that offset.

## Writing

Pass the raster view and an [encoder sink](encoding.md) to
`png::encode(view, sink, options, stop)`. The native writer allocates
three packed rows plus one byte and a bounded IDAT buffer, in addition to
the existing zlib encoder's block storage. The default IDAT capacity is
32 KiB. Choose `filter_` from `png::filter::none`, `sub`, `up`, `average`
or `paeth` (default). Set `interlaced_` for Adam7.

For indexed images supply 1 through 2 raised to the sample depth palette
entries. The writer emits PLTE and any needed tRNS. For gray and RGB,
`options.transparency_` can specify a single transparent sample. Every
other image uses an empty palette. Check the result and require
`encode_status::complete` before publishing. Failed writes and
cancellation can leave an incomplete prefix in the sink. Cancelled
statistics count the original packed pixel bytes read while preparing
rows, including bytes buffered for zlib. Each packed input byte counts
once across Adam7 passes. The output count covers only bytes the sink
accepted.

## Limits

`png::limits` includes the shared image limits (default width and height
up to 1,048,576 each and at most 268,435,456 pixels), maximum stride,
input, output, PNG workspace, chunk count and metadata bytes. Defaults
allow 1,048,576 chunks and 64 MiB total PLTE and ancillary data.
Byte counts and stride otherwise default to the largest representable
values. Set smaller application limits before processing untrusted files.

Decoder input counts the whole file and output counts tightly packed
pixel bytes. The writer uses the opposite direction and excludes stride
padding from its pixel input count. The workspace cap applies to PNG
row, canvas and IDAT storage. Allow separately for the decoder object,
including its fixed zlib state and palette, or the encoder's zlib storage.

See the [PNG specification](https://www.w3.org/TR/png-3/) and
[interoperability checks](../test/interop/README.md#png) for the wire
format and independent test data.
