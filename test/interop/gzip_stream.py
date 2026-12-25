"""Cross-decode RFC 1952 members with Python gzip and zlib."""

import gzip
import random
import subprocess
import sys
import tempfile
import zlib
from pathlib import Path


def run(cli, directory):
    source, target = directory / "input", directory / "output"

    def decode(wire, expected):
        source.write_bytes(wire)
        subprocess.run([cli, "decompress", "--format", "gzip", "--force",
                        "--max-output-size", str(len(expected)), source, target], check=True)
        if target.read_bytes() != expected:
            raise AssertionError(f"gzip output differs for {len(wire)} wire bytes")

    def reject(wire, *options):
        source.write_bytes(wire)
        target.write_bytes(b"preserve me")
        result = subprocess.run([cli, "decompress", "--force", *options, source, target],
                                capture_output=True)
        if not result.returncode or target.read_bytes() != b"preserve me":
            raise AssertionError(f"expected atomic rejection for {options}")

    def encode(plain, *options):
        source.write_bytes(plain)
        subprocess.run([cli, "compress", "--algorithm", "gzip", "--force",
                        *options, source, target], check=True)
        wire = target.read_bytes()
        if gzip.decompress(wire) != plain:
            raise AssertionError(f"Python failed to decode {len(wire)} bytes")
        decoder = zlib.decompressobj(31)
        decoder.decompress(wire)
        if not decoder.eof or decoder.unused_data or wire[:10] != bytes.fromhex("1f8b08000000000000ff"):
            raise AssertionError("expected exactly one deterministic member")
        return wire

    noise = random.Random(1952).randbytes(70000)
    inputs = [b"", b"!", bytes(range(256)), b"a" * 4096, b"ab" * 32768,
              noise, b"RFC 1952 compression\n" * 3200]
    writers, readers = set(), set()
    members = []
    for plain in inputs:
        wire = encode(plain)
        writers.add((wire[10] >> 1) & 3)
        members.append(wire)
        for level in (0, 6, 9):
            reference = gzip.compress(plain, compresslevel=level, mtime=0)
            readers.add((reference[10] >> 1) & 3)
            decode(reference, plain)
    if writers != {0, 1, 2} or readers != writers:
        raise AssertionError(f"missing block types: {writers}, {readers}")

    for count in (65534, 65535, 65536):
        if encode(noise[:count]) != encode(noise[:count], "--block-size", "65535"):
            raise AssertionError("unexpected default block size")
    encode(noise[:16], "--block-size", "1")
    if gzip.decompress(b"".join(members)) != b"".join(inputs):
        raise AssertionError("Python failed to decode concatenated members")

    # Magic in a stored block is payload, even when it starts a valid header.
    false_magic = bytes.fromhex("1f8b08000000000000ff") * 3
    decode(gzip.compress(false_magic, compresslevel=0, mtime=0), false_magic)
    # Optional fields are opaque, including paths and very long comments.
    header = bytes.fromhex("1f8b081e0000000000ff040041420000") + b"../name\0" + b"x" * 70000 + b"\0"
    header += (zlib.crc32(header) & 65535).to_bytes(2, "little")
    named = header + gzip.compress(noise, mtime=0)[10:]
    wire = gzip.compress(b"!", mtime=0) + gzip.compress(b"", mtime=0) + named
    decode(wire, b"!" + noise)
    explicit = ("--format", "gzip")
    reject(wire)
    reject(wire, "--format", "deflate")
    reject(wire, "--format", "zlib")
    reject(wire, *explicit, "--max-output-size", str(len(noise)))
    reject(wire + b"!", *explicit)
    reject(wire + b"\0", *explicit)
    for offset in (-8, -4):
        corrupt = bytearray(wire)
        corrupt[offset] ^= 1
        reject(corrupt, *explicit)
    print(f"Python gzip, zlib {zlib.ZLIB_RUNTIME_VERSION}, stored, fixed, dynamic and concatenated members passed")


if __name__ == "__main__":
    with tempfile.TemporaryDirectory() as work:
        run(sys.argv[1], Path(work))
