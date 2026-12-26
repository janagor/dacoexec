# Packed unsigned integers

Include `<dacoexec/packing.hpp>` for six block operations in
`dacoexec::packing`. Encoders take a span of unsigned 64-bit words and
return a byte vector. Decoders take a byte span, write into a caller span of
unsigned 64-bit words and return `result<void>`. The caller supplies the complete byte extent and
the **original word count**. Keep the count with your data. For example,
the same empty byte string can mean any number of zero-width fields.
The API has no file header, checksum, stream state or CLI selector.

```cpp
#include <cstdint>
#include <dacoexec/packing.hpp>
#include <vector>

int main()
{
  namespace packing = dacoexec::packing;
  std::vector<std::uint64_t> const words{259, 257, 260};
  auto const fixed = packing::pack(words, 9);
  auto const frames = packing::encode_for(words);
  auto const simple = packing::encode_simple8b(words);
  packing::decode_options const limits{.max_input_bytes_ = 64, .max_words_ = 3};
  std::vector<std::uint64_t> restored(words.size());
  return packing::unpack(fixed, 9, words.size(), restored, limits).has_value() && restored == words
      && packing::decode_for(frames, words.size(), restored, limits).has_value() && restored == words
      && packing::decode_simple8b(simple, words.size(), restored, limits).has_value() && restored == words ? 0 : 1;
}
```

## Fixed width

Supply the same width `w` from 0 to 64 to `pack` and `unpack`. The first
field starts at bit zero of byte zero. Write the low bit first, advancing
to the next byte after bit seven. There are exactly `ceil(n*w/8)` bytes
for `n` words. Unused high bits of the final byte must be zero. At width
zero only zeros fit and no bytes are written. At width 64 every unsigned
word fits and appears in little-endian order.

For example, the values 1, 2, 7 at width three give `d1 01` in hex.

## Frame of reference

`encode_for` splits the input into groups of 128, shortening the last
group if needed. Empty input has no groups. Each group starts on a byte
boundary and contains, in order,

1. the group minimum as a little-endian unsigned 64-bit word,
2. one byte giving the bit width of the difference between maximum and minimum,
3. fixed-width values after subtracting the minimum, with the same padding
   rule as above.

A constant group takes nine bytes. For the example above, the minimum is
257 and the two-bit residuals are 2, 0, 3. The bytes are
`01 01 00 00 00 00 00 00 02 32`. Include **all nine metadata bytes per
group** when measuring the encoded size. Account separately for any
external count, width or block boundaries stored by the application.

`decode_for` determines group sizes from the remaining count. It requires
a zero residual in each group and the smallest sufficient width, and
checks the largest residual before adding the minimum back.

## Simple-8b

`encode_simple8b` follows the numeric words produced by
[InfluxDB v1.8.10 EncodeAll](https://github.com/influxdata/influxdb/blob/688e697c51fd5353725da078555adbeff0363d01/pkg/encoding/simple8b/encoding.go).
The project serializes each such word in little-endian order. See the
[reference fixtures](../test/fixtures/packing/README.md) for reproduction.

| Selector | 0 | 1 | 2 | 3 | 4 | 5 | 6 | 7 | 8 | 9 | 10 | 11 | 12 | 13 | 14 | 15 |
| --- | --- | --- | --- | --- | --- | --- | --- | --- | --- | --- | --- | --- | --- | --- | --- | --- |
| Count | 240 | 120 | 60 | 30 | 20 | 15 | 12 | 10 | 8 | 7 | 6 | 5 | 4 | 3 | 2 | 1 |
| Bits per value | 0 | 0 | 1 | 2 | 3 | 4 | 5 | 6 | 7 | 8 | 10 | 12 | 15 | 20 | 30 | 60 |

Take the first selector in table order whose full group is available and
fits. Selectors 0 and 1 require runs of ones and use no payload bits.
Otherwise every value must fit in the indicated unsigned width. The
largest possible value is 2^60 − 1. Put the selector in bits 60–63 and
the first field in the least significant bits. Fill subsequent fields
toward bit 59. All unused bits must be zero, including bits 56–59 for
selectors 8 and 9. A group never contains invented values to round up
the count. For a single 5 the word is `f000000000000005`, written as
`05 00 00 00 00 00 00 f0`.

`decode_simple8b` accepts any valid grouping with the exact total count,
including an empty sequence of groups for zero words.

## Bounds and errors

A decoder checks `decode_options::max_input_bytes_` (default 32 MiB)
then `max_words_` (default 2,097,152 words, or 16 MiB) before expanding.
These limits apply to zero-width and implicit groups too. Supply larger
limits explicitly when decoding a larger block. Encoders use the supplied
word extent. Discard destination contents on failure. Decoders do not allocate.
Encoders still throw `dacoexec::exception` with these codes.

| Code | Reason |
| --- | --- |
| `invalid_argument` | Caller width above 64 or a value outside the encoder's domain |
| `capacity_exceeded` | Encoded input exceeds its byte limit or destination is short |
| `output_limit_exceeded` | Requested count exceeds its word limit |
| `numeric_overflow` | Unrepresentable result size or frame reconstruction overflow |
| `truncated_input` | Short fields, header or word, or insufficient Simple-8b groups |
| `invalid_payload` | Trailing data, nonzero padding, invalid frame metadata or too many values in a group |

All operations run in O(n + b) time for n words and b input or output
bytes. Each selector search considers at most 16 fixed-size groups.
Decoding needs 8n bytes of caller storage. Encoding requests these capacities, excluding allocator
overhead and any implementation-specific over-allocation.

| Encoding | Requested bytes |
| --- | --- |
| Fixed width | ceil(nw / 8) |
| Frame of reference | 8n + 9 ceil(n / 128) |
| Simple-8b | 8n |

Caller-owned input remains live separately. Stack scratch is constant.
There is no staged block, retained history, model or candidate allocation.
