# DPP1 order-two PPM archives

Prediction by partial matching (PPM) uses short contexts to predict bytes.
DPP1 defines a project-specific PPM variant with a fresh model and
[range stream](range-coding.md) per compressed frame. It requires a DPP1
reader and is incompatible with PPMd and DAC1.

```sh
dacoexec compress --algorithm ppm --block-size 65536 input.bin output.dpp
dacoexec decompress --max-output-size 1048576 output.dpp restored.bin
```

```cpp
#include <algorithm>
#include <dacoexec/ppm.hpp>
#include <dacoexec/views.hpp>
#include <span>
#include <string_view>

int main()
{
  constexpr std::string_view input = "AAAAAAAAAAAAAAAAZ";
  auto archive = dacoexec::ppm::compress(input, { .block_size_ = 16 });
  auto plain = dacoexec::ppm::decompress(archive, { .max_output_bytes_ = input.size() });
  auto lazy = input | dacoexec::views::encode::ppm({ .block_size_ = 16 })
                    | dacoexec::views::decode::ppm();
  return std::ranges::equal(plain, std::as_bytes(std::span(input)))
          && std::ranges::equal(lazy, plain) ? 0 : 1;
}
```

The stream functions `ppm::compress_stream` and `ppm::decompress_stream`
accept a byte range, a destination (iterator, ostream or span sink) and
optional codec options. They report input bytes, output bytes and data
frame count. Exhaust a decode view to check END and exact EOF.

## Layout and bounds

DPP1 uses the [native envelope](archive-formats.md). The first eight bytes
are `44 50 50 31 00 00 00 00`. Each frame starts with a one-byte tag,
then three little-endian u32 values giving plaintext size N, payload size P
and IEEE CRC32 of the plaintext. Tag `00` holds N RAW bytes. Tag `01`
holds a complete range stream of P bytes, including finalization. There
are no transmitted counts, order markers or end symbols. Tag `ff`
requires three zero fields and immediate EOF.

Writers select compression only for P < N. Readers accept expanded
compressed bodies within limits. The default block is 1 MiB. Both
`block_size_` and `max_frame_size_` must be between 1 byte and 16 MiB.
The latter defaults to 16 MiB and bounds N and P before allocation.
The decoder checks the remaining `max_output_bytes_` budget before
decoding, then verifies each frame before publication. The default total
is UINT64_MAX. Zero allows only empty output.

For sixteen ASCII A bytes, N = 16 and P = 6. The payload is
`00 40 ff ff bf 00`. The [fixture generator](../test/fixtures/ppm/README.md)
also produces a six-A tie that selects RAW and a longer escape trace.

## Interval rules

1. Start a frame with empty history and zero counts. For each new byte,
   clear the exclusion set and visit available suffixes of length 2, 1
   and 0, longest first. The empty suffix is the order-zero row.
2. Within each row omit previously excluded symbols. Skip the row if
   no observed symbols remain. Otherwise allocate their counts in
   ascending byte order, then ESC with weight equal to the number of
   distinct remaining symbols. Encode the symbol if present. Otherwise
   encode ESC, exclude every observed symbol in this row and descend.
3. At order −1 assign unit frequency to each unexcluded byte in ascending
   order. An empty set here is invalid. The first byte always uses this
   distribution with total 256. All intervals use the shared integer
   range engine, with at most four intervals per byte.
4. After obtaining the byte, increment its count in **every** available
   context of order 0 through 2, including skipped rows. When a row's
   count sum exceeds 32768, halve all its counts rounding upward.
   Finally append the byte to history, keeping only the last two bytes.

Decode exactly N symbols, then require the range decoder's `finish()` to
consume the entire payload with terminal code zero. Short initialization,
missing normalization bytes, impossible escapes and trailing range bytes
raise `invalid_payload`.

## Working memory

For R active rows, counter storage is 512R bytes. R includes the root
and is at most 1 + 256 + 65536 = 65793. Each additional row is allocated
on demand. A row also stores two u32 totals and two size_t scan bounds.
The index contains 256 order-one row pointers, 256 order-two group
pointers and 256 row pointers per allocated group (at most 256 groups).
Allow for unique_ptr size, alignment and allocation overhead. Remaining
history, range state and 256-bit exclusion masks have fixed size.

Add staged input B plus the range candidate buffer to encode, or P plus
N bytes to decode. A range interval has total at most 32768 + 256.
Starting at width at least 2^24, even a unit frequency requires at most
two normalization shifts. Thus the logical candidate length is at most
8N + 5 bytes including finalization. The candidate transfers ownership
without a second payload copy. Budget overlapping vector capacities during
growth, previous view buffers and any caller-owned result separately as
described in the [memory guide](archive-formats.md#sequential-working-memory).

## Checked decoding design

The current vector, stream and view readers use range exceptions and
throw on an impossible escape at order −1. Reuse DCR1 byte normalization,
native frame verification and dense byte/pair storage. Keep a cursor,
exclusions and the active history across page boundaries. Each transition
must either take one range byte or select one interval, scanning at most
four suffixes of 256 symbols each.

For frame limit B budget B bytes of plaintext, a two-byte index for
each of 65536 byte pairs, alignment and min(B, 256) + min(B, 65536)
context slots. The root and pair bitmap have fixed size. Check the
independent [escape trace](../test/fixtures/ppm/escape.trace), threshold
crossing and expanded frames. DPC1 shares these counts, exclusions and
suffix rules.
