"""Generate DSS1 fixtures independently from the envelope and token layout."""
import struct
import zlib
from pathlib import Path

directory = Path(__file__).parent
header = b"DSS1" + bytes(4)
end = b"\xff" + bytes(12)


def frame(plain, tokens=None):
    body = plain if tokens is None else tokens
    return struct.pack("<BIII", int(tokens is not None), len(plain),
                       len(body), zlib.crc32(plain)) + body


repeat = frame(b"A" * 6, bytes.fromhex("01 41 00 20"))
frames = {
    "empty": b"",
    "raw": frame(b"Z"),
    "repeat": repeat,
    "tie": frame(b"AAAA"),
    "reset": repeat + frame(b"A" * 6, bytes.fromhex("00 00 30")),
    "flags": frame(b"A" * 6, bytes.fromhex("81 41 00 20")),
}
for name, data in frames.items():
    archive = header + data + end
    (directory / (name + ".dss")).write_bytes(archive)
    (directory.parents[2] / "fuzz_test/corpus/lzss_decoder" / name).write_bytes(archive)
