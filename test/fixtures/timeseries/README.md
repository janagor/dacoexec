# Time series fixtures

The scalar oracle in `generate.py` is original dacoexec test code. It
uses CPython 3.13.13 (PSF license) with no dependencies or flags. The
profile is defined by [the project specification](../../../docs/timeseries.md).
The source revision is pinned by its SHA-256 below. Each row gives the
decimal sample count, that many decimal timestamp and value-bit pairs,
then the expected hexadecimal bytes. For example the first singleton
encodes as `ffffffffffffffff7ff0000000000001`. The generator concatenates
binary strings, selects signed fields with arbitrary-precision arithmetic
and searches for the first and last set character in each XOR.

From the repository root run

```sh
python3 test/fixtures/timeseries/generate.py >test/fixtures/timeseries/blocks.txt
```

```text
d9efd5b372ffdef5e0668b6291e9c216df2b9b34b16068bfb6bea320350b7295  test/fixtures/timeseries/generate.py
34ae68c199107ff426bff75cc70dabc0fac5030d81d54fdc91dff5654ad94b1b  test/fixtures/timeseries/blocks.txt
```

Recreate the fuzz seeds with the same interpreter from the repository root.

```python
from pathlib import Path
base = Path('fuzz_test/corpus/timeseries_decoder')
for name, data in {
    'empty':bytes(2),
    'repeat':b'\x03\x00'+bytes(25),
    'padding': b'\x02\x00'+bytes(24)+b'\x01',
    'reuse': b'\x02\x00'+bytes(24)+b'\x80',
    'width': b'\x02\x00'+bytes(24)+b'\xff\xff',
    'overflow': b'\x02\x00'+b'\xff'*24+b'\x00',
    'limit': b'\x01\x10',
    'special':b'\x07\x00'+bytes.fromhex(Path('test/fixtures/timeseries/blocks.txt').read_text().splitlines()[19].split()[-1]),
}.items():
    (base/name).write_bytes(data)
base = base.with_name('timeseries_round_trip')
(base/'bytes').write_bytes(bytes(range(256)))
(base/'reuse').write_bytes(b''.join(bytes(15)+bytes([i]) for i in [0,0x90,0x90,0x80,0]))
```
