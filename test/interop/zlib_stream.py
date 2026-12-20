"""Cross-decode RFC 1950 streams with the Python standard library."""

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
        subprocess.run([cli, "decompress", "--format", "zlib", "--force",
                        "--max-output-size", str(len(expected)), source, target], check=True)
        if target.read_bytes() != expected:
            raise AssertionError(f"DEFLATE output differs for {len(wire)} wire bytes")

    def reject(wire, *options):
        source.write_bytes(wire)
        target.write_bytes(b"preserve me")
        result = subprocess.run([cli, "decompress", "--force", *options, source, target],
                                capture_output=True)
        if not result.returncode or target.read_bytes() != b"preserve me":
            raise AssertionError(f"expected atomic rejection for {options}")

    def encode(plain, *options):
        source.write_bytes(plain)
        subprocess.run([cli, "compress", "--algorithm", "zlib", "--force",
                        *options, source, target], check=True)
        wire = target.read_bytes()
        decoder = zlib.decompressobj(15)
        result = decoder.decompress(wire) + decoder.flush()
        if result != plain or not decoder.eof or decoder.unused_data or decoder.unconsumed_tail:
            raise AssertionError(f"Python failed to decode {len(wire)} bytes exactly")
        if wire[:2] != bytes.fromhex("789c") or int.from_bytes(wire[-4:], "big") != zlib.adler32(plain):
            raise AssertionError("incorrect zlib framing")
        return wire

    noise = random.Random(1950).randbytes(70000)
    inputs = [b"", b"!", bytes(range(256)), b"a" * 4096, b"ab" * 32768,
              noise, b"RFC 1950 compression\n" * 3200]
    writers, readers = set(), set()
    for plain in inputs:
        wire = encode(plain)
        writers.add((wire[2] >> 1) & 3)
        decode(wire, plain)
        for bits in (9, 12, 15):
            for level, strategy in [(0, zlib.Z_DEFAULT_STRATEGY), (6, zlib.Z_DEFAULT_STRATEGY),
                                    (9, zlib.Z_FIXED)]:
                encoder = zlib.compressobj(level, wbits=bits, strategy=strategy)
                wire = encoder.compress(plain) + encoder.flush()
                readers.add((wire[2] >> 1) & 3)
                decode(wire, plain)
    if writers != {0, 1, 2} or readers != writers:
        raise AssertionError(f"missing block types: {writers}, {readers}")

    for count in (65534, 65535, 65536):
        if encode(noise[:count]) != encode(noise[:count], "--block-size", "65535"):
            raise AssertionError("unexpected default block size")
    encode(noise[:16], "--block-size", "1")
    prefix = noise[:16384]
    encoder = zlib.compressobj(6, wbits=15)
    wire = encoder.compress(prefix) + encoder.flush(zlib.Z_SYNC_FLUSH)
    wire += encoder.compress(prefix) + encoder.flush()
    decode(wire, prefix * 2)
    explicit = ("--format", "zlib")
    reject(wire)
    reject(wire, "--format", "deflate")
    reject(wire[2:-4], *explicit)
    reject(wire, *explicit, "--max-output-size", "32767")
    reject(wire[:-1] + bytes([wire[-1] ^ 1]), *explicit)
    reject(wire + wire, *explicit)
    reject(wire + b"!", *explicit)
    for cut in range(1, 5):
        reject(wire[:-cut], *explicit)
    encoder = zlib.compressobj(wbits=15, zdict=prefix)
    reject(encoder.compress(prefix) + encoder.flush(), *explicit)
    print(f"zlib {zlib.ZLIB_RUNTIME_VERSION}, stored, fixed, dynamic and multiblock streams passed")


if __name__ == "__main__":
    with tempfile.TemporaryDirectory() as work:
        run(sys.argv[1], Path(work))
