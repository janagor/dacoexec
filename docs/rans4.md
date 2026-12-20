# Four-state rANS

This scalar coder interleaves four independent byte-normalized rANS
states over one static DAN1 probability model. It uses no SIMD. For
background see [Interleaved entropy coders](https://arxiv.org/abs/1402.3392).

## Encoding

Set each lane to L = 2^23. The state interval between symbols is
[L, 256 L), or [8388608, 2147483648). For model precision p, M = 2^p.
Process original indices i from N−1 down to zero, selecting lane i mod 4.
For a symbol with positive frequency f and cumulative start c, while
state x is at least (L / M) × 256 × f, push x mod 256 onto the shared
stack and replace x with floor(x / 256). Then set x to
floor(x / f) × M + (x mod f) + c. Only the selected lane changes.

Write the four resulting states as little-endian u32 values in lane order
0, 1, 2, 3. Pop the stack into the payload until empty. This reverses
the entire emission sequence, including bytes emitted by one symbol.

For example, force a private payload for input 1 1 0 0 1 0 1 0 1 with
p = 12 and frequencies (4095, 1). Thresholds are 2146959360 and 524288.

| i | Symbol | Lane | Bytes pushed (hex) | Updated state |
|---|---|---|---|---|
| 8 | 1 | 0 | 00 | 134221823 |
| 7 | 0 | 3 | | 8390656 |
| 6 | 1 | 2 | 00 | 134221823 |
| 5 | 0 | 1 | | 8390656 |
| 4 | 1 | 0 | ff 0f | 8392703 |
| 3 | 0 | 3 | | 8392705 |
| 2 | 0 | 2 | | 134254600 |
| 1 | 1 | 1 | 00 | 134254591 |
| 0 | 1 | 0 | ff | 134283263 |

The payload in hex is

```text
ff ff 00 08  ff 8f 00 08  08 90 00 08  01 10 80 00
ff 00 0f ff 00 00
```

## Decoding

Validate all four states against the interval above. For N < 4, every
lane numbered N or higher must equal L. Visit indices i in ascending
order. In lane i mod 4, find the symbol whose cumulative interval
contains slot x mod M. Replace x with f × floor(x / M) + slot − c,
then read bytes from the shared payload while x < L, updating
x to 256 × x + byte. After N outputs, all four states must equal L
and no payload bytes may remain. An invalid state, missing
renormalization byte or trailing payload byte gives `invalid_payload`.
