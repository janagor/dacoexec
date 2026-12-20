"""Generate offline LZ4F vectors and fuzz seeds from the pinned library."""
import ctypes as c
from pathlib import Path
import sys

lib = c.CDLL(sys.argv[1])
compress = lib.LZ4F_compressFrame
compress.restype = c.c_size_t
compress.argtypes = [c.c_void_p, c.c_size_t, c.c_void_p, c.c_size_t, c.c_void_p]
plain = b"A" * 300
buffer = c.create_string_buffer(1024)
length = compress(buffer, len(buffer), plain, len(plain), None)
assert length <= len(buffer)
wire = buffer.raw[:length]
Path("test/fixtures/lz4/frame.bin").write_bytes(wire)
seeds = Path("fuzz_test/corpus/lz4_frame_decoder")
seeds.mkdir(exist_ok=True)
(seeds / "frame").write_bytes(wire)
(seeds / "short").write_bytes(wire[:-1])
(seeds / "checksum").write_bytes(wire[:6] + bytes([wire[6] ^ 1]) + wire[7:])
skip = bytes.fromhex("502a4d1804000000") + b"skip"
(seeds / "concat").write_bytes(wire + skip + wire)
(seeds / "linked").write_bytes(bytes.fromhex(
    "04224d184040c00100008041000000800900000003010050414141414100000000"))
round_trip = Path("fuzz_test/corpus/lz4_frame_round_trip")
round_trip.mkdir(exist_ok=True)
(round_trip / "repeat").write_bytes(plain)
print(wire.hex())
