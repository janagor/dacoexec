# DAH1 fixtures and FGK update traces

The [independent Python model](generate.py) implements the
[DAH1 profile](../../../docs/adaptive_huffman.md) using parent references,
a linear leader search and subtree exchange by identity. It uses no
dacoexec code. The source revision is pinned by SHA-256 below. The
generator and fixtures are original repository material. Python 3.13.13
(PSF license) supplies binary packing and zlib 1.3.2 (zlib license)
computes CRC32. Run without interpreter flags from the repository root.

```sh
python3 test/fixtures/adaptive_huffman/generate.py
sha256sum test/fixtures/adaptive_huffman/{generate.py,trace.txt,*.dah}
```

Each archive starts with DAH1 and four zeros, and ends with ff followed
by twelve zeros. The generator also writes identical decoder fuzz seeds.

| File stem | Frame contents |
| --- | --- |
| empty | No data |
| raw | RAW 5a |
| tie | RAW 41 41 chosen over 41 80 |
| repeat | 41 f8 for six A bytes |
| mixed | A compressed two-pass sample from the generator |
| padding | 41 f9 with nonzero padding |
| duplicate | repeat then 41 20 80 attempting to introduce A twice |

For each byte of mixed, trace.txt gives the decimal byte and live node
count, then one row per node after the update. Fields are order number,
path (a dash for root), weight and decimal byte (−1 for NYT and branches).

```text
efad89d6cc234fc504a9f277fff482bb4d974f8938bef2997ee49a8af21aa48d  test/fixtures/adaptive_huffman/generate.py
dad39fd5f995af9de50a4c1cb06766105cf355e5b725b9b12e505883d7a7fd21  test/fixtures/adaptive_huffman/trace.txt
3a0e114dc45033984eafa817f49159f8e876fe83d8dba02779264a49bc32363b  test/fixtures/adaptive_huffman/duplicate.dah
649a1ec1e93a91723ef83fad67a3217e98a32226227a8e056b2d8f547e5ae0ad  test/fixtures/adaptive_huffman/empty.dah
972b0591136ab36b40f435528409d855ca8d7e6eeb4404330e9db4655ced22a1  test/fixtures/adaptive_huffman/mixed.dah
9ea398d4cff1a8f758d7b5e7f38aafbf8215439763c49c7e6a0849eb043c83ce  test/fixtures/adaptive_huffman/padding.dah
ea18f36977758238267279a3663b6a515e1626b6e382f8a88d68a8a680f1bbca  test/fixtures/adaptive_huffman/raw.dah
81415e88d7921057b800ea7e5e5317a76b835fafb221f4370ed28475fbfe7349  test/fixtures/adaptive_huffman/repeat.dah
d3643a552a615452f943418438fdfb16615e0a8afb0696a9af8a6e1f4818a1a9  test/fixtures/adaptive_huffman/tie.dah
```
