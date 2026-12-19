# D771 fixtures

Each archive begins with `44 37 37 31 00 00 00 00` and ends with `ff`
followed by twelve zero bytes. The table gives every byte in between.

| File | ASCII output | Data frame (hex) |
| --- | --- | --- |
| empty.d77 | empty | none |
| raw.d77 | B | `00 01 00 00 00 01 00 00 00 31 cf d0 4a 42` |
| repeat.d77 | AAAAAA | `01 06 00 00 00 05 00 00 00 7e de 1c aa 02 41 01 00 02` |
| expanded.d77 | A | `01 01 00 00 00 02 00 00 00 8b 9e d9 d3 00 41` |
| tie.d77 | AAAAAB | `00 06 00 00 00 06 00 00 00 c4 8f 15 33 41 41 41 41 41 42` |

The tokens were chosen by hand and the headers and CRCs assembled with
Python's standard library independently of dacoexec. The repeat frame
contains a literal A and a distance-one copy of five bytes. The expanded
frame demonstrates a valid compressed body larger than its output.
The tie candidate `02 41 01 00 01 42` occupies six bytes, so RAW wins.

Run this script from the fixture directory to reproduce the files.

```python
import struct
import zlib
from pathlib import Path

def archive(name, tag, plain, body):
    frame = struct.pack("<BIII", tag, len(plain), len(body), zlib.crc32(plain))
    wire = b"D771" + bytes(4) + frame + body
    if plain:
        wire += b"\xff" + bytes(12)
    Path(name + ".d77").write_bytes(wire)

archive("empty", 255, b"", b"")
archive("raw", 0, b"B", b"B")
archive("repeat", 1, b"AAAAAA", bytes.fromhex("02 41 01 00 02"))
archive("expanded", 1, b"A", bytes.fromhex("00 41"))
archive("tie", 0, b"AAAAAB", b"AAAAAB")
```
