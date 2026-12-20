# Raw LZ4 reference block

The [LZ4 v1.10.0 library](https://github.com/lz4/lz4/tree/ebb370ca83af193212df4dcbadcc5d87bc0de2f0/lib)
uses the two-clause BSD license. On Linux x86-64, Clang 22.1.5 and
CPython 3.13.13 (PSF license, default flags) produced
`1f 41 01 00 ff 14 50 41 41 41 41 41` for 300 copies of ASCII A.
The generator also writes valid and malformed decoder seeds and a
round-trip seed. Offline tests read the committed fixture directly.

```sh
git clone -b v1.10.0 --depth 1 https://github.com/lz4/lz4 out/pr24-lz4
test "$(git -C out/pr24-lz4 rev-parse HEAD)" = ebb370ca83af193212df4dcbadcc5d87bc0de2f0
clang -O2 -fPIC -shared out/pr24-lz4/lib/lz4.c -o out/pr24-liblz4.so
python3 test/fixtures/lz4/generate.py out/pr24-liblz4.so
sha256sum out/pr24-lz4/lib/lz4.{c,h} test/fixtures/lz4/{generate.py,repeat.bin}
```

Configure tests with `-Ddacoexec_LIBLZ4_SOURCE_DIR="$PWD/out/pr24-lz4"`
to enable live comparison. Build `dacoexec_lz4_interop` and run
`ctest --test-dir build -R '^interop[.]lz4$' --no-tests=error` in the
chosen build tree. Compare decoded bytes in both directions. The linked
case checks that decoding fails without the dictionary and succeeds with it.

```text
9396f7de527bc8435de9c7569fb7998e56545a84b4f3c2d808c0235c01774539  out/pr24-lz4/lib/lz4.c
26b82efc53d1570f3b54eef02e9c4764c1ad374ff03cac04e2ced5ea4d4c552f  out/pr24-lz4/lib/lz4.h
5d0e790f3758006cd68e2d13c36ba6643d093c8c6f148410a3024f6be4ce502e  test/fixtures/lz4/generate.py
69aa2b3e8017a5a7d7c1c87dd11563b68b922e0ca09468652b4fa2ecd8d6af6c  test/fixtures/lz4/repeat.bin
```
