# D781 fixtures

Each archive begins with `44 37 38 31 00 00 00 00` and ends with `ff`
followed by twelve zero bytes. The table gives every byte in between.

| File | ASCII output | Data frame (hex) |
| --- | --- | --- |
| empty.d78 | empty | none |
| raw.d78 | B | `00 01 00 00 00 01 00 00 00 31 cf d0 4a 42` |
| repeat.d78 | 18 A bytes | `01 12 00 00 00 11 00 00 00 25 bb 9b bf 00 00 41 01 00 41 02 00 41 03 00 41 04 00 41 03 00` |
| expanded.d78 | A | `01 01 00 00 00 03 00 00 00 8b 9e d9 d3 00 00 41` |
| tie.d78 | 15 A bytes | `00 0f 00 00 00 0f 00 00 00 d2 78 7a 00 41 41 41 41 41 41 41 41 41 41 41 41 41 41 41` |

The five handwritten pairs spell runs of one through five A bytes.
They tie RAW at 15 bytes. An additional index 3 spells three more A bytes
and makes the candidate smaller than RAW. The expanded fixture forces the
first pair into a compressed frame to exercise the reader.

Run this Python script in the fixture directory to reproduce the headers,
checksums and payloads independently of dacoexec.

```python
import struct
import zlib
from pathlib import Path

def frame(tag, plain, body):
    return struct.pack("<BIII", tag, len(plain), len(body), zlib.crc32(plain)) + body

def archive(name, frames):
    wire = b"D781" + bytes(4) + frames + frame(255, b"", b"")
    Path(name + ".d78").write_bytes(wire)

pairs = bytes.fromhex("00 00 41 01 00 41 02 00 41 03 00 41 04 00 41")
repeat = frame(1, b"A"*18, pairs + bytes.fromhex("03 00"))
archive("empty", b"")
archive("raw", frame(0, b"B", b"B"))
archive("expanded", frame(1, b"A", pairs[:3]))
archive("repeat", repeat)
archive("tie", frame(0, b"A"*15, b"A"*15))
```

The [reset test](../../lz78_tests.cpp) generates a longer trace in memory.
All A/B words of lengths 1 through 15 in breadth-first order give 65534
insertions. Sixteen A bytes yield the last pair (`ff 7f 41`) and reset the
dictionary. The next A gives `00 00 41` and one more A gives terminal
`01 00`. A separate two-way trie checks the entire trace.
