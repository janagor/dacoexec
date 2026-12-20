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

## LZ4F frame fixture

With the same pinned source, license and tools, LZ4F_compressFrame with
default preferences writes the following 27 bytes for 300 ASCII A bytes.
The stream omits content and block checksums. The generator also writes
a checksum mutation, a truncation, concatenated frames separated by a
skip, a hand-built linked example and a round-trip seed.

```text
04 22 4d 18 60 40 82 0c 00 00 00 1f 41 01 00 ff 14 50 41 41 41 41 41 00 00 00 00
```

```sh
clang -O2 -shared -fPIC out/pr24-lz4/lib/{lz4,lz4hc,lz4frame,xxhash}.c -o out/pr25-ref.so
python3 test/fixtures/lz4/frame.py out/pr25-ref.so
sha256sum out/pr24-lz4/lib/{lz4hc,lz4frame,xxhash}.{c,h} test/fixtures/lz4/frame.{py,bin}
cmake --build build --target dacoexec_lz4_frame_interop
ctest --test-dir build -R '^interop[.]lz4_frame$' --no-tests=error
```

```text
126cafafdb91767e6e55238298a910903851b35b2cee27ce80ae2280469ee232  out/pr24-lz4/lib/lz4hc.c
e43824e8a9ba16f54100c4ccbccfa5782a858ca9ab83c48aac303fea3e76e21e  out/pr24-lz4/lib/lz4hc.h
44f421bea199c7f11da263c717f063228cd2c8c05a8384d327b49cc81ccfbac4  out/pr24-lz4/lib/lz4frame.c
b845db4b7ee1bfa64b8f641a94f62e7f636a8b5d673cc61766413782283aaad1  out/pr24-lz4/lib/lz4frame.h
b667033dc735fb5ea5648e0a61a2e065e5ef5bbda53669730063bd856c643c48  out/pr24-lz4/lib/xxhash.c
aefdd236f35130495c18764cabed3f7b216906855fc5e6a9025cd2040bc84444  out/pr24-lz4/lib/xxhash.h
e7f99c92ba7682d9c901453c05b225f9c665bdb6ababed2c8af4fd5a4d7eff9b  test/fixtures/lz4/frame.py
af406faa45a7fae7157bc78e6cf3cbd146ff652e80dfb0a015d069b8f6eb1ae6  test/fixtures/lz4/frame.bin
```
