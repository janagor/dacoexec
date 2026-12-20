# rANS4 fixtures

The generator is original dacoexec test code for the
[project's four-lane profile](../../../docs/rans4.md). The source revision
is pinned by SHA-256 below. It uses CPython 3.13.13 (PSF license) without
flags or third-party packages. It tries a full arbitrary-precision
transition to decide whether another byte must be emitted.

`repeated.dan` represents 4096 copies of ASCII A. All four initial states
are 8388608. `rans4.dan` represents 16 repetitions of ASCII ABBAABAB.
Its 32-byte payload in decoder order is

```text
00 00 80 00 ff 0f 80 00 55 0d 80 00 aa 02 80 00
00 ff 55 aa 00 fb 51 aa 00 f8 50 a8 00 00 00 00
```

`rans4-invalid.dan` replaces lane 3 with zero for `invalid_payload`.
Both two-symbol archives double as decoder seeds. Regenerate and
verify from the repository root.

```sh
python3 test/fixtures/rans4/generate.py
grep -E '^[0-9a-f]{64}  ' test/fixtures/rans4/README.md | sha256sum --check
```

```text
dd697ebef633ed01867793b01f9e2f44843928524f659b1fa64418f729df45b9  test/fixtures/rans4/generate.py
7f2a59bdcdca297fa4c1cfe93283cd61a2aa64139a4fc15d87b3f0723de32efa  test/fixtures/rans4/repeated.dan
519c4f6976154d1094f3089b512807767e7457601525267bdfb02405ab713b11  fuzz_test/corpus/ans_decoder/rans4-invalid.dan
7bda12eda57c4b14aa4428d9967c507864c4dc05b3fc5d9f04ae4e09a18bad6d  fuzz_test/corpus/ans_decoder/rans4.dan
```
