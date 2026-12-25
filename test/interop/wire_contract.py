"""Check the annotated byte boundaries independently of the library."""

import struct
import zlib
from pathlib import Path

fixtures = Path(__file__).resolve().parents[1] / "fixtures"
repeat = (fixtures / "rle/repeat.drl").read_bytes()
assert repeat[:8] == b"DRL1" + bytes(4)
kind, size, body, crc = struct.unpack("<BIII", repeat[:21][8:])
assert (kind, size, body, crc) == (1, 4, 2, zlib.crc32(b"AAAA"))
assert size > 3 and repeat[21:23] == b"\x81A"
assert repeat[23:] == b"\xff" + bytes(12)

raw = bytes.fromhex("72 04 0c 08 00")
assert zlib.decompress(raw, -15) == b"AAAA"
plain = b"Wikipedia"
wrapped = (fixtures / "zlib/wikipedia.z").read_bytes()
member = (fixtures / "gzip/wikipedia.gz").read_bytes()
assert wrapped[2:13] == member[10:21]
assert zlib.decompress(wrapped[2:13], -15) == plain
assert wrapped[13:] == struct.pack(">I", zlib.adler32(plain))
assert member[21:] == struct.pack("<II", zlib.crc32(plain), len(plain))

for data, bits, end in [(wrapped, 15, 13), (member, 31, 21)]:
    decoder = zlib.decompressobj(bits)
    assert decoder.decompress(data[:end]) == plain and not decoder.eof
    try:
        decoder.decompress(bytes([data[end] ^ 1]) + data[end + 1 :])
    except zlib.error:
        pass
    else:
        raise AssertionError("corrupt checksum accepted")

    # A host must check unused input even when the first stream is valid.
    decoder = zlib.decompressobj(bits)
    assert decoder.decompress(data + b"bad") == plain and decoder.eof
    assert decoder.unused_data == b"bad"
    if bits == 31:
        try:
            zlib.decompress(decoder.unused_data, bits)
        except zlib.error:
            pass
        else:
            raise AssertionError("invalid second member accepted")
