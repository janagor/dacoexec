"""Freeze a nonempty raw block produced by the pinned liblzf checkout."""
import ctypes
import struct
import sys
from pathlib import Path

directory = Path(__file__).parent
compress = ctypes.CDLL(sys.argv[1]).lzf_compress
compress.argtypes = [ctypes.c_void_p, ctypes.c_uint, ctypes.c_void_p, ctypes.c_uint]
compress.restype = ctypes.c_uint
plain = b"A" * 300
buffer = ctypes.create_string_buffer(2 * len(plain))
count = compress(plain, len(plain), buffer, len(buffer))
assert 0 < count < len(plain)
body = buffer.raw[:count]
(directory / "repeat.bin").write_bytes(body)
corpus = directory.parents[2] / "fuzz_test/corpus"
(corpus / "lzf_round_trip/repeat").write_bytes(plain)
for name, expected, wire in [("repeat", len(plain), body), ("short", 10, b"\x00A\xe0"),
                             ("initial", 3, b"\x20\x00"), ("overrun", 3, b"\x00A\x20\x00")]:
    (corpus / "lzf_decoder" / name).write_bytes(struct.pack("<H", expected) + wire)
