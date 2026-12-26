# Integer codes

Include `<dacoexec/integer.hpp>` or the umbrella header. In
`dacoexec::integer`, each `write_NAME(writer, value)` appends one codeword
and each `read_NAME(reader)` consumes one. Pass the order as a final
argument for Exp-Golomb. All use caller-owned [bit I/O](../include/dacoexec/bit.hpp).
Consecutive codes can cross byte boundaries. There is no header, alignment,
stored order, count or end marker for the enclosing stream.

```cpp
#include <cstddef>
#include <cstdint>
#include <dacoexec/integer.hpp>
#include <iterator>
#include <vector>

int main()
{
  namespace code = dacoexec::integer;
  std::vector<std::byte> bytes;
  dacoexec::bit_writer out(std::back_inserter(bytes));
  if (!code::write_omega(out, 1).has_value()
      || !code::write_sleb128(out, -624485).has_value()) { return 1; }
  std::vector<std::uint64_t> const values{0, 7, UINT64_MAX};
  if (!code::write_exp_golomb_sequence(out, values, 0).has_value()) { return 1; }
  auto const done = out.finish();
  if (!done.has_value()) { return 1; }
  auto const pad = *done.value_if();
  dacoexec::bit_reader in;
  if (!in.reset(bytes, bytes.size() * 8 - pad).has_value()) { return 1; }
  auto const first = code::read_omega(in);
  auto const second = code::read_sleb128(in);
  if (!first.has_value() || *first.value_if() != 1
      || !second.has_value() || *second.value_if() != -624485) { return 1; }
  std::vector<std::uint64_t> result(values.size());
  if (!code::read_exp_golomb_sequence(in, values.size(), result, 0).has_value()) { return 1; }
  return result == values && in.remaining_bits() == 0 ? 0 : 1;
}
```

Use `bit_writer out{std::span(buffer)}` for a bounded destination. An
exhausted span gives `capacity_exceeded`, including for runs of unary bits.
For a native iterator, ensure space for all emitted bytes. Check each
`result<void>`. Only the owner calls `finish()`, which returns a checked
zero padding count. Discard partial output on failure. Supply the valid bit
length to the reader. For Gamma, Delta, Golomb, Rice, Fibonacci, Omega and
Exp-Golomb, `write_NAME_sequence(out, range)` takes a single-pass range of
unsigned integers up to 64 bits, excluding
bool. Scalar reads return a checked integer. `read_NAME_sequence(in, count,
destination)` returns `result<void>`. Supply a span of at least count uint64
values. A short destination gives `capacity_exceeded` before reading any bits.
The same final order argument applies to both Exp-Golomb sequence operations.
A zero count consumes nothing. For LEB128 and its variants, loop over scalar
calls for the desired count.

Gamma, Delta, Rice and Golomb reads also support counted sequences. Supply
the Rice shift (0 through 63) or positive 32-bit Golomb divisor after the
destination for reads or after the value or range for writes. Optional `decode_limits` bound the unary run of ones, excluding
the terminating zero. A run above `max_unary_bits_` gives
`codeword_limit_exceeded`. The default limit is UINT64_MAX.

## Wire rules

Each group is written MSB first, even at a nonzero bit offset. All forms
are canonical. Signed values are int64 and unsigned values are uint64.

| NAME | Domain | Maximum bits | Encoding |
| --- | --- | ---: | --- |
| `gamma` | positive | 127 | Leading zeros followed by the binary integer, as below. |
| `delta` | positive | 76 | Gamma of the binary width, then all bits below the leading one. |
| `rice` | unsigned | variable | For shift k, write x >> k ones, a zero, then k low bits. |
| `golomb` | unsigned | variable | For divisor d, write floor(x/d) ones and a zero. For w = ceil(log2 d), c = 2^w − d, write remainder r in w−1 bits if r < c, otherwise r+c in w bits. |
| `uleb128`, `varint` | unsigned | 80 | Low seven-bit group first. Set the high bit of every octet except the last. Zero is `00`. |
| `sleb128` | signed | 80 | Same grouping with sign extension. Stop when extending bit 6 of the current octet reproduces all higher bits. |
| `zigzag_uleb128` | signed | 80 | Map x to 2x for x ≥ 0 or −2x−1 for x < 0, then ULEB128. |
| `fibonacci` | positive | 93 | Greedily subtract the largest weight that fits, using 1, 2, 3, 5, … . Emit selected bits from lowest weight to highest used, then another one. The first adjacent ones end the code. |
| `omega` | positive | 76 | Start with a zero terminator. While x > 1, prepend x in binary and replace x with its bit length minus one. |
| `exp_golomb` | unsigned | 129 − k | For order k in 0 through 63 write gamma of 1 + floor(x / 2^k), followed by the k low bits of x, MSB first. |

For instance ULEB128 of 624485 is `e5 8e 26` and SLEB128 of −624485
is `9b f1 59`. SLEB128 of −1 is `7f`, while ZigZag gives `01`.
Fibonacci of 4 is `1011` and omega of 4 is `101000`. Gamma writes
the binary integer preceded by one fewer zeros than its binary length.
For order zero and UINT64_MAX, gamma of 2^64 is 64 zeros, one, then
64 zeros. This case uses no wider integer type.

## Errors and cost

Read failures carry `errc`, a field and the offending bit or first missing bit when known.
Writer codec failures also return diagnostics. `to_positive` adds one with a
`numeric_overflow` check, and `from_positive` rejects zero.

1. Invalid order, including for an empty sequence, fails with
   `invalid_argument` before any I/O. A zero positive-domain value fails
   with the same code before that value's first bit.
2. Reading a required bit, octet or fixed-width field beyond the limit
   gives `truncated_input`. Already consumed fields stay consumed.
3. At octet ten only unsigned `00` or `01`, or signed `00` or `7f`, fit.
   Any other octet including continuation gives `numeric_overflow`.
   A redundant final zero or sign group gives `invalid_payload`.
   No eleventh octet is touched.
4. Impossible Fibonacci sums or weights past F93, an omega continuation
   requiring 64 or more additional bits, and Exp-Golomb prefixes with
   more than 64 − k leading zeros give `numeric_overflow`. With exactly
   64 − k zeros, read the complete gamma suffix first. Any nonzero suffix
   overflows before the k low bits are read.

A successful read leaves the next code untouched. A failed sequence retains
earlier values. Source and sink exceptions propagate without rollback.
A failed or finalized bit writer reports `invalid_state` on a subsequent
valid write. Full bytes may already have reached the sink.

Work is linear in encoded bits and value count, including unary prefixes.
No heap storage is needed for successful coding beyond caller storage.
Peak live storage is the caller's input, output and cursors plus constant
scalar state and one scratch array at most. Fibonacci encoding uses
92 bools and a shared read-only table of 92 uint64 weights. Omega encoding
uses four width/value pairs. Decoders stage a single value, and the bit
writer buffers one partial byte. There is no retained history. See the
[offline fixtures](../test/fixtures/integer/README.md) for the independent
Python comparison.
