# DPC1 order-three PPM archives

The project profiles `ppm-c` and `ppm-d` share [DPP1](ppm.md) exclusion
and update rules with an additional order-three context. PPM-D here
means a particular escape weighting rule. PPMd streams are outside this
format. DPP1 remains a separate order-two archive.

```cpp
#include <algorithm>
#include <dacoexec/ppm3.hpp>
#include <span>
#include <string_view>

int main()
{
  namespace codec = dacoexec::ppm3;
  constexpr std::string_view input = "ABXCBYABZABYABXABZ";
  auto wire = codec::compress(input, { .coder_ = codec::entropy_coder::ppm_d });
  return std::ranges::equal(codec::decompress(wire), std::as_bytes(std::span(input))) ? 0 : 1;
}
```

## Intervals

1. Reset all history and counts per frame. For each symbol visit the
   available suffixes of length 3, 2, 1 and 0, longest first. Allocate
   a triple row when that suffix first predicts a byte, in input order.
   After 16384 distinct triples, retain and update the existing rows.
   Skip missing triples without eviction. Shorter rows remain unrestricted.
2. Start each symbol with no exclusions. Skip a row with no eligible
   observed symbols. Otherwise use ascending byte order followed by ESC.
   For an eligible count c, PPM-C assigns c and PPM-D assigns 2c − 1.
   In both profiles ESC gets the number of eligible distinct bytes.
3. On a hit, code the byte and stop. Otherwise code ESC and exclude all
   symbols observed in that row. At order −1 code the byte among all
   unexcluded values in ascending order with unit weights and no ESC.
   Reaching order −1 with no remaining byte is invalid.
4. Increment the byte's count in every available row of orders 0 to 3,
   including skipped and unvisited rows. If the unweighted sum in a row
   exceeds 32768 halve each count rounding up. Append the byte to history.

## Layout and checks

Use the [native envelope](archive-formats.md) with ASCII DPC1 then four
zeros. Each tag precedes three little-endian u32 fields for plaintext
length N, body length P and IEEE CRC32 of the plaintext. Tag 01 selects
`entropy_coder::ppm_c` (default) and 02 selects `entropy_coder::ppm_d`.
Both may occur in one archive. P counts one complete [range stream](range-coding.md),
including five final shifts. Its initial zero byte precedes a big-endian
code. Require exactly N symbols, exact byte consumption and zero terminal
code without bit padding. Writers use RAW (00) for ties or expansion.
Readers accept expanded frames within limits. END (ff and three zero
fields) must be followed by EOF.

The stream functions, statistics, size limits and verified publication
rules match [DCR1](context_range.md#limits-and-publication). Impossible
escapes, short range data within P or surplus range bytes raise
`invalid_payload`. A physical short read raises `truncated_archive`.
CRC failure raises `checksum_mismatch` before the frame reaches the sink.
Earlier verified frames can already have been delivered.

## Cost

Let R ≤ 65793 count the occupied rows of orders 0 through 2 and
H ≤ min(N, 16384) the occupied triples. Each row has 256 u16 counts,
two u32 totals and two size_t scan bounds. The index includes 512
pointers and up to 256 groups of 256 pointers plus H ordered map nodes
each holding a u32 key and a triple row. Budget alignment, map links and
allocator overhead separately. The root, 512 pointers, three-byte
history, exclusion bitsets and range state use fixed stack space.
Allow O(log(H + 1)) stack for map operations. Time per frame is
O(N × (5 × 256 + log(H + 1))).

Add staged input capacity B and candidate buffer C to model storage for
encoding, or P + N bytes for decoding. A total of at most 65536 requires
at most two normalization shifts per interval. Five intervals per byte
give at most 10N + 5 logical candidate bytes. Budget overlapping vector
capacities during growth. The candidate transfers without a second copy.
Caller storage and collecting results are additional.
See the [independent fixtures](../test/fixtures/models/README.md).

## Checked decoding design

The current vector and stream readers add an allocating map to the
throwing PPM suffix and range machinery. Reuse DPP1's checked suffix cursor
and add a compressed binary radix tree for order-three histories. Reserve
min(B, 16384) extra contexts and twice as many tree slots in caller storage,
plus alignment. A branch tests one history bit, giving a depth bound of
24 and at most two passes per insertion. Freeze only unseen keys at
capacity. Exercise both frame tags and mixed profiles against the
[independent fixtures](../test/fixtures/models/README.md), the existing
reference traces, rescaling and the capacity transition.
