# Raw LZF reference block

The [reference checkout](https://github.com/nemequ/liblzf/tree/fb25820c3c0aeafd127956ae6c115063b47e459a)
uses the two-clause BSD license. On Linux x86-64, Clang 22.1.5 and
CPython 3.13.13 (PSF license, no extra interpreter flags) produced
`01 41 41 e0 ff 00 e0 17 00 01 41 41` for 300 copies of ASCII A.
The offline tests decode the committed bytes. The generator also writes
the round-trip seed and decoder seeds prefixed with a u16 plaintext size.

```sh
git clone https://github.com/nemequ/liblzf out/pr23-liblzf
git -C out/pr23-liblzf checkout fb25820c3c0aeafd127956ae6c115063b47e459a
clang -O2 -DINIT_HTAB=1 -DSTRICT_ALIGN=1 -fPIC -shared \
  out/pr23-liblzf/lzf_c.c out/pr23-liblzf/lzf_d.c -o out/pr23-liblzf.so
python3 test/fixtures/lzf/generate.py out/pr23-liblzf.so
sha256sum out/pr23-liblzf/{lzf_c.c,lzf_d.c,lzf.h,lzfP.h} test/fixtures/lzf/{generate.py,repeat.bin}
```

For live comparisons, configure tests with
`-Ddacoexec_LIBLZF_SOURCE_DIR="$PWD/out/pr23-liblzf"` and run
`ctest --test-dir build -R '^interop[.]lzf$' --no-tests=error` after
building. Both directions compare plaintext because encoders may choose
different matches.

```text
4bfdcaf680d41cd4aabfee24bf27cf056a30991d14307dd562f2cbdc4e28f428  out/pr23-liblzf/lzf_c.c
2971c51488a47f77450010469a22b8f4eb4bc93353f016ce3eae7a3ec4a659ef  out/pr23-liblzf/lzf_d.c
6e7524acae2bb1c98efe178cdc3b3e927d38253da409c785efb3f700feec9348  out/pr23-liblzf/lzf.h
f1eb9c6058a919b787b09c1734e83e107b12a5bc1222f38b55d55c27d3f45525  out/pr23-liblzf/lzfP.h
24b2d51cc77d36906349e4be7bf6cf60650b3d61636522ae8eb9932555d2d7c9  test/fixtures/lzf/generate.py
90fc2794aea17102a5d0c945f714dbd8552cf2300af56fac75f2c935e4ddd35e  test/fixtures/lzf/repeat.bin
```
