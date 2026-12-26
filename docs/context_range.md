# DCR1 higher-order range archives

Use `range1` for one byte of history and `range2` for two bytes.
Both use the [integer range engine](range-coding.md). Existing
[DAC1](dac1.md) archives keep their original models and magic.

```cpp
#include <algorithm>
#include <dacoexec/context_range.hpp>
#include <span>
#include <string_view>

int main()
{
  namespace codec = dacoexec::context_range;
  constexpr std::string_view input = "abababababababababababababababab";
  auto wire = codec::compress(input, { .coder_ = codec::entropy_coder::range2 });
  return std::ranges::equal(codec::decompress(wire), std::as_bytes(std::span(input))) ? 0 : 1;
}
```

## Model and layout

Each compressed frame starts with empty history. Select the longest
available suffix up to the profile order. Use a distinct startup row for
the empty suffix and, in order two, a separate row for the first single
byte. For example, the contexts for `ABAC` in order two are empty, A,
AB and BA. Create rows lazily with 256 unit weights in ascending byte
order. Code the byte using the sum of all smaller weights as its lower
endpoint. Increment only that byte in the selected row. If the total now
exceeds 32768, replace every weight c by ceil(c/2) and recompute the total.
Append the byte to history after updating the row.

The [native envelope](archive-formats.md) begins with ASCII DCR1 and four
zeros. After each tag come little-endian u32 values N, P and IEEE CRC32
of the N plaintext bytes. Tag 01 selects `entropy_coder::range1` (default)
and 02 selects `entropy_coder::range2`. P counts the complete byte-oriented
range stream including its five final shifts. The initial code follows
a zero byte in big-endian order. Decode N symbols, consume every byte and
require a zero terminal code. There is no bit padding. Writers choose RAW
(tag 00) when P would be at least N. Readers allow expanded candidates
and mixed tags. END (ff with three zero fields) requires immediate EOF.

## Limits and publication

`compress_stream` and `decompress_stream` take a byte range and a byte
iterator, ostream or span sink. Statistics count all input and output
bytes and data frames. The default block is 1 MiB. Both block size and
frame limit accept 1 byte through 16 MiB. The latter defaults to 16 MiB
and bounds N and P before allocation. The cumulative `max_output_bytes_`
defaults to UINT64_MAX. Decode checks the budget before expanding each
frame and publishes only CRC-verified frames. Earlier writes remain on
later failures. Client exceptions propagate. A short physical read raises
`truncated_archive`. Short or trailing range data within P raises
`invalid_payload`. The [native error table](archive-formats.md#validation-and-publication)
covers invalid options, header and tag errors, limits and checksum failure.

## Cost

For a nonempty frame of N bytes, R ≤ min(N, 65793) rows hold 256 u16
counts and one u32 total each. Order one has at most 257 rows. The model
contains the root and 512 index pointers on the stack. Each of at most
256 allocated order-two groups adds 256 pointers. Reserve space for
alignment, two history bytes, fixed range state and allocator overhead.
Worst-case time is O(256N), including row setup and rescaling.

For staged block capacity B and model storage W above, budget B + C + W
on encode and P + N + W on decode. C covers overlapping vector capacities
during growth. At most two normalization shifts per byte yield at most
2N + 5 logical candidate bytes. No extra candidate copy is required.
Caller storage and the result of a collecting API are additional.
See the [independent fixtures](../test/fixtures/models/README.md).

## Checked decoding design

The current vector and stream readers use throwing range initialization,
interval selection, normalization and final-state checks. A checked range
state can read a byte at a time, keeping a partial code across input pages
and advancing one model interval per work unit when normalized. Accept
tag 01 and tag 02 independently in each frame. Reject a bad leading zero,
out-of-model code, short normalization, nonzero terminal code and surplus
data. Verify CRC over the restored bytes before publication.

For frame limit B use B bytes of caller plaintext and up to min(B, 65793)
rows. Keep a fixed pair presence bitmap, plus a two-byte index per
possible pair in caller workspace. Construct only rows visited this
frame, reserving room for alignment. Test both profiles against the
independent startup and rescaling intervals, the mixed archives and the
[fixture generator](../test/fixtures/models/generate.py).
