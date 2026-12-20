# RFC 1950 reference vector

Generated from ASCII `Wikipedia` without a newline using
[CPython v3.13.13](https://github.com/python/cpython/tree/v3.13.13)
(PSF license, GCC 15.2.0 build on Linux x86-64) and
[zlib v1.3.2](https://github.com/madler/zlib/tree/v1.3.2) (zlib license).
The reference libz.so.1 SHA-256 was
`cabeb1d2ef07d1c984e8cf77772c2234746abcd523986dc9e21826a5a5e13674`.
The [RFC 1950](https://www.rfc-editor.org/rfc/rfc1950.html) stream uses
level 6, the default strategy and positive window bits. Reproduce from
the repository root with no extra interpreter flags.

```sh
python3 - <<'PY'
import sys, zlib
from pathlib import Path
assert sys.version_info[:3] == (3, 13, 13)
assert zlib.ZLIB_RUNTIME_VERSION == "1.3.2"
wire = zlib.compress(b"Wikipedia", level=6, wbits=15)
assert wire.hex() == "789c0bcfccce2c484dc94c040011e60398"
Path("test/fixtures/zlib/wikipedia.z").write_bytes(wire)
PY
sha256sum test/fixtures/zlib/wikipedia.z
```

```text
b1af3447137b091fa720dbd5015dba2cb4a98db3f17a5ef06b0528e047c66364  test/fixtures/zlib/wikipedia.z
```
