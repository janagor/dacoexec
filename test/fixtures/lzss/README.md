# DSS1 independent fixtures

The [generator](generate.py) uses hand-packed tokens from the
[DSS1 layout](../../../docs/lzss.md), independently of the C++ encoder.
Its only external components are CPython 3.13.13 (PSF license) and
zlib 1.3.2 (zlib license) for CRC32. Run without interpreter flags from
the repository root to reproduce both the archives and decoder seeds.

```sh
python3 test/fixtures/lzss/generate.py
sha256sum test/fixtures/lzss/{generate.py,*.dss}
```

All streams have magic DSS1 and four zero bytes, followed by these
frames and a final ff with twelve zero bytes. The Python script gives
the exact 13-byte header calculation.

| File | Expected frame data |
| --- | --- |
| empty | No data frames |
| raw | RAW 5a |
| tie | RAW 41 41 41 41 chosen over 01 41 00 00 |
| repeat | 01 41 00 20 producing six copies of 41 |
| flags | 81 41 00 20 rejected for nonzero unused flags |
| reset | repeat then 00 00 30 rejected for an initial match |

```text
d8a49dd3e52736cf5de958470b645e9b991525972246c2ff0c151b29795f0840  test/fixtures/lzss/generate.py
d29197ae20ef978e5237f83f4bb287744110bb34436e9896dd4a6b7f70b79dba  test/fixtures/lzss/empty.dss
8a8db32a0bd2abbf5b2228bb6464106a26fa72beaceeed6301ffaf6f2dad8202  test/fixtures/lzss/flags.dss
9c4c882c8f50c6ec431f6076a24323e0dbf2466735a13ac988ec4f7bd5878163  test/fixtures/lzss/raw.dss
b5b6cfe3e41a4282c6bdeef92c7925a93451b3110562c7f0ee17bfd0a02ceca7  test/fixtures/lzss/repeat.dss
06e0feaf1721c19431432762fcc2db784b35bfdfb2933973e4643c7919174b5b  test/fixtures/lzss/reset.dss
1b74d9cd1118623d4c55134257f2c877389ecd7838c63df56f9325861b10ee61  test/fixtures/lzss/tie.dss
```
