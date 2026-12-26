# Gorilla-style time series

[`<dacoexec/timeseries.hpp>`](../include/dacoexec/timeseries.hpp) encodes
one bounded block of timestamp and value pairs. This project profile draws
on the [Gorilla paper](https://pages.cs.wisc.edu/~yxy/cs839-s20/papers/gorilla.pdf).
It defines its own timestamp fields, XOR metadata and termination rules.
It makes no database storage compatibility claim.

Each `sample` holds two unsigned 64-bit integers. `timestamp_` counts
caller-defined ticks in nondecreasing order. Equal timestamps are legal.
`value_bits_` contains the exact binary64 bit pattern, including signed
zeros, infinities and NaN payloads. The codec uses integer operations only.
Keep the tick unit, sample count and byte extent alongside the block.

```cpp
#include <cstddef>
#include <span>
#include <dacoexec/timeseries.hpp>
#include <vector>

int main()
{
  namespace ts = dacoexec::timeseries;
  std::vector<ts::sample> const points{
    {100, 0}, {102, 0x8000000000000000ULL}, {104, 0x8000000000000000ULL}
  };
  std::vector<std::byte> bytes(19 * points.size());
  auto const size = ts::encode(points, bytes);
  if (!size.has_value()) { return 1; }
  auto const block = std::span(bytes).first(*size.value_if());
  std::vector<ts::sample> output(points.size());
  return ts::decode(block, points.size(), output).has_value() && output == points ? 0 : 1;
}
```

## Block layout

Start fresh on each call. Append fields MSB first, filling each byte from
bit 7 to bit 0. Write each timestamp field immediately followed by its value
field. There are no headers or separators. The first pair is a 64-bit
timestamp followed by a 64-bit value. The second timestamp field is the
unsigned 64-bit interval since the first timestamp.

For the third and subsequent timestamp fields, subtract the preceding
interval from the current interval. Select the first matching row and
write the prefix followed by the signed two's-complement field.

| Interval change | Prefix | Additional bits |
| --- | --- | ---: |
| 0 | `0` | 0 |
| −64 through 63 | `10` | 7 |
| −256 through 255 | `110` | 9 |
| −2048 through 2047 | `1110` | 12 |
| −2^63 through 2^63−1 | `1111` | 64 |

Timestamps and intervals must fit unsigned 64 bits without wraparound.
These checked differences have different arithmetic from the modular
predictors in [numeric.hpp](numeric.md).

After the first value, take the bitwise XOR with the preceding value.

- An unchanged value writes `0` and preserves any active window.
- If the active window contains all set XOR bits, write `10` and the
  whole window of XOR bits, including any zeros at either end.
- Otherwise write `11`, the leading zero count in six bits and the
  significant width minus one in six bits. Write the XOR bits from the
  highest through the lowest set bit. This exact window becomes active.

No window is initially active. To decode a window of width W and leading
count L, shift the W bits left by 64 − L − W and XOR with the preceding
value. For example, XOR `0x90` opens a window with L = 56 and W = 4,
sending `11 111000 000011 1001`. A subsequent XOR of `0x10` reuses it
with `10 0001`.

Decode exactly the supplied sample count. Pad only the last byte with
zero low bits. The empty block has zero bytes and zero samples. The
count is authoritative since zero padding can otherwise look like
additional regular, unchanged samples. There is no checksum.

## Limits and failures

`decode_options` defaults to 32 MiB of compressed input and 1,048,576
samples. The decoder checks the byte limit (`capacity_exceeded`) then
the sample limit (`output_limit_exceeded`) before writing. For larger
blocks pass explicit limits. Decoding returns `result<void>`. Encoding returns
`result<std::size_t>` with the byte count. Both require disjoint spans.
A short destination gives `capacity_exceeded`. Discard destination contents
on failure. Decoder offsets count bits from the MSB of the first byte
and identify the offending field or first missing bit.

- `invalid_argument` reports backwards input timestamps.
- `numeric_overflow` reports an unrepresentable capacity, bit count,
  signed change, reconstructed interval or timestamp.
- `truncated_input` reports insufficient bits for a requested field.
- `invalid_payload` reports a nonminimal timestamp code, missing window,
  impossible window size, zero XOR under a changed marker, redundant or
  nonminimal new window, nonzero padding or trailing bytes.

Both operations run in O(N) time for N samples without allocations.
19N bytes suffice for encoding, rounding up a per-sample upper bound
of 68 timestamp bits plus 78 value bits. Decoding needs N slots.
Scratch on the stack is constant, consisting of bit I/O state, timestamps,
the previous value, window limits and scalar temporaries. There is no
staged input or additional heap history.

See the [independent bit oracle and fixtures](../test/fixtures/timeseries/).
