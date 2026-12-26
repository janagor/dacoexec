# Reversible numeric transforms

Include `<dacoexec/numeric.hpp>`. Each function in `dacoexec::numeric`
borrows a span. Inverse operations accept the destination as a final
argument and return `result<void>`. Supply space for the whole block. The caller preserves the block boundary and element width. Every
call resets its state. Empty blocks are valid. There is no header, end
marker, checksum or automatic conversion between numbers and bytes.

## Word predictors

Pass a mutable or const span of unsigned 8-, 16-, 32- or 64-bit words.
All results, including intermediate differences and sums, wrap modulo
2 raised to the word width. Each predictor copies the first word.

| Forward | Remaining words | Inverse |
| --- | --- | --- |
| `differences` | `d[i] = x[i] - x[i-1]` | `inverse_differences` adds each difference to the previous restored word |
| `second_differences` | Keep `d[1]`, then emit `d[i] - d[i-1]` from index 2 | `inverse_second_differences` sums from index 1 to restore the differences, then sums the whole block |
| `xor_previous` | `x[i] ^ x[i-1]` using original neighbors | `inverse_xor_previous` takes the cumulative XOR |

For 8-bit words `[255, 0, 2]`, the three outputs are `[255, 1, 2]`,
`[255, 1, 1]` and `[255, 255, 2]`. These are word operations. To store
the results, choose a byte order explicitly. For floating-point bit
patterns, use `std::bit_cast` to an equal-sized unsigned type first.

```cpp
#include <array>
#include <cstdint>
#include <dacoexec/numeric.hpp>
#include <span>

int main()
{
  namespace num = dacoexec::numeric;
  std::array<std::uint8_t, 3> const input{255, 0, 2};
  auto const residuals = num::second_differences(std::span(input));
  std::array<std::uint8_t,3> restored{};
  if(!num::inverse_second_differences(std::span(residuals),restored).has_value()){return 1;}
  return restored.back() == 2 ? 0 : 1;
}
```

## Byte and bit planes

Pass a byte span and a width W of 1, 2, 4 or 8 bytes. The span must
contain N whole elements. Byte positions follow memory order starting at
zero. Both inverse functions need the same width as the forward call.

* `byte_shuffle` stores byte position p of element i at `p*N + i`.
  `byte_unshuffle` reads that offset into `i*W + p`.
* `bit_shuffle` processes consecutive groups of eight elements independently.
  Within a group, output byte `8*p + b` stores bit b of byte position p
  from each element. Element i contributes bit i, with both bit indices
  counted from the least significant bit. `bit_unshuffle` reads bit i of
  that output byte into bit b of byte `i*W + p` in the restored group.
  Both directions copy the final zero to seven elements verbatim.

For these nine two-byte elements, the [fixtures](../test/fixtures/numeric/)
give the exact layout in hex.

```text
input   01 81   00 00   01 02   00 00   00 00   00 00   00 02   00 00   aa bb
bytes   01 00 01 00 00 00 00 00 aa   81 00 02 00 00 00 02 00 bb
bits    05 00 00 00 00 00 00 00   01 44 00 00 00 00 00 01   aa bb
```

To invert the bit shuffle, `05` sets bit 0 of the first byte in
elements 0 and 2. In the next eight planes, `01` at both ends restores
`81` in element 0, and `44` restores bit 1 in elements 2 and 6.
The final `aa bb` stays together.

## Bounds and errors

A bad shuffle width (even for an empty span) or incomplete element throws
`dacoexec::exception` with `errc::invalid_argument`. Every whole-element
prefix is legal, so a shorter complete block or an incorrect but compatible
width cannot be detected. All word values and full byte patterns are valid.
A count above the result vector's `max_size()` throws `errc::capacity_exceeded`
before allocation. Allocation exceptions propagate. No partial result escapes.

For B input bytes the work is O(B). Caller storage is B bytes. Peak
additional heap is one result vector with B bytes of elements, excluding
allocator overhead and any extra capacity. There is no staged block,
model, candidate or scratch allocation. The stack holds a constant number
of words, indices, iterators and vector metadata. Second differences reuse
the result for the extra pass.
