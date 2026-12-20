# Mixed integer fixtures

These records use the [integer wire rules](../../../docs/integer.md).
The [arbitrary-precision reference](../../interop/integer.py) was written
for dacoexec at baseline `e73f71aec3cee2a3a922ba724939c296f964f5c3`.
Its SHA-256 below pins the generation source. Both source and fixtures
use the same terms as the dacoexec tests. No third-party code or data is
incorporated. Run from the repository root with CPython 3.13.13, no extra
flags or packages.

```sh
python3 test/interop/integer.py --fixtures
grep -E '^[0-9a-f]{64}  ' test/fixtures/integer/README.md | sha256sum --check
```

Each row gives the unsigned value x, signed value s and order k followed
by valid bit count and exact padded bytes for files 0.bin through 3.bin.
The fields are VarInt(x), SLEB128(s), ZigZag + ULEB128(s), Fibonacci and
omega of max(1, x), then Exp-Golomb(x, k).

```text
(0, 0, 0) 28 000000d0
(624485, -624485, 3) 168 e58e269bf159c99d4c0925451d2730eca00009876d
(18446744073709551615, -9223372036854775808, 0) 538 ffffffffffffffffff018080808080808080807fffffffffffffffffff01505141151224024488a08a5d7fffffffffffffffff0000000000000000400000000000000000
(18446744073709551615, 9223372036854775807, 63) 475 ffffffffffffffffff01ffffffffffffffffff00feffffffffffffffff01505141151224024488a08a5d7fffffffffffffffff2fffffffffffffffe0

e284bd758d4d1f17d3c29c9b2acd697722f7de67f9475486f6c9012cab931454  test/interop/integer.py
98f99bb798d5d3539be9e1babbcc050dc779f8759f318287b430a787cfd3ae61  test/fixtures/integer/0.bin
f9d9f027a5711c22dad4e11b1d5ef28ca46dfc35589998d285f71e29a5159f05  test/fixtures/integer/1.bin
0304b51147516b6d74598119977c31a5dce82d1141e393bf7cb1ab5e90868a7e  test/fixtures/integer/2.bin
06f84a454b2df1adc81774d6bedf8e414df234258439a2f075c594713ce87bb2  test/fixtures/integer/3.bin
```
