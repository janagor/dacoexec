# DPP1 reference frames

Run `python3 test/fixtures/ppm/generate.py` from the repository root.
The script uses a Python map keyed by suffix strings, Counter rows,
sorted sets of eligible bytes and an arbitrary-precision lower endpoint
serialized big-endian. It generates every interval and range byte without
using the production code. Framing uses struct and zlib.crc32.

| Fixture | Plaintext | Encoding |
| --- | --- | --- |
| empty.dpp | empty | END only |
| raw.dpp | Z | RAW |
| tie.dpp | A × 6 | RAW on a six-byte tie |
| expanded.dpp | A | Six-byte range payload |
| repeat.dpp | A × 16 | Compressed |
| escape.dpp | ABXCBYABZABYABXABZ × 3 | Compressed |

Each line in `escape.trace` gives cumulative, frequency and total for
one range step. The first Z escapes orders 2, 1 and 0 in sequence.
Tests compare all 64 steps in both directions and check the archive bytes.

The [decoder corpus](../../../fuzz_test/corpus/ppm_decoder) repeats the
six archives and adds four malformed frames. Three shorten initialization,
append a trailing byte or change the terminal code of the repeated A
payload. The fourth codes an impossible order-zero ESC after all 256
bytes have been observed and no lower-order symbol is available.
