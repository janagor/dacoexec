# DLW1 fixtures

The common header is `44 4c 57 31 00 00 00 00`. END is `ff` followed by
twelve zero bytes. The table gives all bytes between these markers.

| File | ASCII output | Data frame (hex) |
| --- | --- | --- |
| empty.dlw | empty | none |
| raw.dlw | B | `00 01 00 00 00 01 00 00 00 31 cf d0 4a 42` |
| repeat.dlw | AAAAAA | `01 06 00 00 00 05 00 00 00 7e de 1c aa 04 11 00 10 10` |
| expanded.dlw | A | `01 01 00 00 00 02 00 00 00 8b 9e d9 d3 04 10` |
| tie.dlw | AAA | `00 03 00 00 00 03 00 00 00 a7 31 a0 66 41 41 41` |

The compressed bodies are hand-packed. Six A bytes give phrases A, AA
and AAA with 12-bit hex codes `041 100 101` and a zero padding nibble.
A single A gives `041` and a padding nibble, forced into a compressed
frame to test a body larger than its output. Three A bytes give `041 100`,
tying the three-byte RAW frame body.

Run the following Python in this directory to reproduce the five archives
independently of dacoexec. The [payload tests](../../lzw_tests.cpp) also
use a separate string dictionary and pairwise packing for a longer
trace that fills and freezes the dictionary.

```python
import struct
import zlib
from pathlib import Path

def frame(tag, plain, body):
    return struct.pack("<BIII", tag, len(plain), len(body), zlib.crc32(plain)) + body

def archive(name, frames):
    wire = b"DLW1" + bytes(4) + frames + frame(255, b"", b"")
    Path(name + ".dlw").write_bytes(wire)

repeat = frame(1, b"A"*6, bytes.fromhex("04 11 00 10 10"))
archive("empty", b"")
archive("raw", frame(0, b"B", b"B"))
archive("expanded", frame(1, b"A", bytes.fromhex("04 10")))
archive("repeat", repeat)
archive("tie", frame(0, b"AAA", b"AAA"))
```
