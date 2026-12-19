# DBR1 fixtures

Run this Python script in this directory to reproduce the archives. The
packet bytes and rows were calculated by hand, independently of dacoexec.
Python supplies little-endian fields and IEEE CRC32 over the original bytes.

| File | Plaintext | Explanation |
| --- | --- | --- |
| empty.dbr | empty | Header and END only |
| raw.dbr | Z | One RAW byte |
| repeat.dbr | AAAAAAAAA | Row 0, rank 65 followed by eight zeros |
| tie.dbr | AAAAAAAA | Row 0 and packets `00 41 84 00` would tie RAW at eight bytes |
| expanded.dbr | A | Force the six-byte compressed body with one literal rank |
| periodic.dbr | babababababababa | The eight rotations starting in a sort first, so row 8 starts the b group. The last column is eight b bytes then eight a bytes. Each group yields rank 98 followed by seven zeros. |

```python
import struct
import zlib
from pathlib import Path

def frame(tag, plain, body):
    return struct.pack("<BIII", tag, len(plain), len(body), zlib.crc32(plain)) + body

def archive(name, frames):
    wire = b"DBR1" + bytes(4) + frames + frame(255, b"", b"")
    Path(name + ".dbr").write_bytes(wire)

archive("empty", b"")
archive("raw", frame(0, b"Z", b"Z"))
archive("repeat", frame(1, b"A"*9, bytes.fromhex("00 00 00 00 00 41 85 00")))
archive("tie", frame(0, b"A"*8, b"A"*8))
archive("expanded", frame(1, b"A", bytes.fromhex("00 00 00 00 00 41")))
archive("periodic", frame(1, b"ba"*8, bytes.fromhex("08 00 00 00 00 62 84 00 00 62 84 00")))
```
