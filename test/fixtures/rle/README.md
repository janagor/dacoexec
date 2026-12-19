# DRL1 fixtures

These wire bytes were assembled by hand with Python's standard library,
independently of dacoexec. Every file starts with `44 52 4c 31 00 00 00 00`
and ends with `ff` followed by twelve zero bytes. `empty.drl` contains only
those two records. The remaining files each have one intervening data frame.

| File | ASCII output | Complete data frame (hex) |
| --- | --- | --- |
| raw.drl | B | `00 01 00 00 00 01 00 00 00 31 cf d0 4a 42` |
| repeat.drl | AAAA | `01 04 00 00 00 02 00 00 00 f1 08 0d 9b 81 41` |
| expanded.drl | A | `01 01 00 00 00 02 00 00 00 8b 9e d9 d3 00 41` |
| tie.drl | AAAB | `00 04 00 00 00 04 00 00 00 4b 59 04 02 41 41 41 42` |

The repeat control is 125 + 4. A single literal has control zero.
The expanded example is deliberately larger than the original. For AAAB
the packets `80 41 00 42` tie RAW, so the encoder emits RAW.

To regenerate a nonempty file, supply the tag, plaintext and body from
the table to this function.

```python
import struct
import zlib

def archive(tag, plain, body):
    frame = struct.pack("<BIII", tag, len(plain), len(body), zlib.crc32(plain))
    return b"DRL1" + bytes(4) + frame + body + b"\xff" + bytes(12)

assert archive(1, b"AAAA", b"\x81A") == open("repeat.drl", "rb").read()
```
