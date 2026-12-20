"""Regenerate the pinned liblz4 fixture and fuzzer seeds from the project root."""
import ctypes
from pathlib import Path
import sys

library = ctypes.CDLL(sys.argv[1])
compress = library.LZ4_compress_default
compress.argtypes = [ctypes.c_char_p, ctypes.c_char_p, ctypes.c_int, ctypes.c_int]
compress.restype = ctypes.c_int
plain = b"A" * 300
buffer = ctypes.create_string_buffer(512)
count = compress(plain, buffer, len(plain), len(buffer))
assert count > 0
wire = buffer.raw[:count]
Path(__file__).with_name("repeat.bin").write_bytes(wire)
seeds = Path("fuzz_test/corpus")
(seeds / "lz4_round_trip/repeat").write_bytes(plain)
for name, data in {
    "empty": b"\0",
    "repeat": wire,
    "dictionary": b"ABCDEFGHI" + b"\x03\x02\0\x50abcde",
    "offset": b"\x10A\x01",
    "zero": b"\x10A\0\0",
    "extension": b"\xf0\xff",
    "tail": wire[:-1],
}.items():
    (seeds / "lz4_decoder" / name).write_bytes(data)
