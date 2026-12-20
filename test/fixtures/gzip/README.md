# RFC 1952 reference vector

Generated from ASCII `Wikipedia` without a newline using
[CPython v3.13.13](https://github.com/python/cpython/tree/v3.13.13)
(PSF license, GCC 15.2.0 build on Linux x86-64) and
[zlib v1.3.2](https://github.com/madler/zlib/tree/v1.3.2) (zlib license).
The reference libz.so.1 SHA-256 was
`cabeb1d2ef07d1c984e8cf77772c2234746abcd523986dc9e21826a5a5e13674`.
The [RFC 1952](https://www.rfc-editor.org/rfc/rfc1952.html) stream uses
level 6, the default strategy and a zero modification time. Reproduce from
the repository root with no extra interpreter flags.

```sh
python3 - <<'PY'
import gzip, sys, zlib
from pathlib import Path
assert sys.version_info[:3] == (3, 13, 13)
assert zlib.ZLIB_RUNTIME_VERSION == "1.3.2"
wire = gzip.compress(b"Wikipedia", compresslevel=6, mtime=0)
assert wire.hex() == "1f8b08000000000000ff0bcfccce2c484dc94c04002ec0aaad09000000"
Path("test/fixtures/gzip/wikipedia.gz").write_bytes(wire)
PY
sha256sum test/fixtures/gzip/wikipedia.gz
```

```text
31f554d3985c648526f6d388b3a06884e7f87b2e3758273853a284b74d4845b1  test/fixtures/gzip/wikipedia.gz
```
