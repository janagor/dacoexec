"""Cross-decode BZh members with Python bz2 and optionally bzip2 1.0.8."""
import bz2
from pathlib import Path
import random
import subprocess
import sys
import tempfile


def run(cli, reference, directory):
    source, target = directory / "input", directory / "output"

    def decode(wire, expected):
        source.write_bytes(wire)
        subprocess.run([cli, "decompress", "--format", "bzip2", "--force",
                        "--max-output-size", str(len(expected)), source, target], check=True)
        if target.read_bytes() != expected:
            raise AssertionError(f"bzip2 output differs for {len(wire)} wire bytes")

    def check(plain, level):
        source.write_bytes(plain)
        subprocess.run([cli, "compress", "--algorithm", "bzip2", "--force",
                        "--level", str(level), source, target], check=True)
        wire = target.read_bytes()
        reader = bz2.BZ2Decompressor()
        if (wire[:4] != f"BZh{level}".encode() or reader.decompress(wire) != plain
                or not reader.eof or reader.unused_data):
            raise AssertionError(f"Python failed to decode one complete BZh{level} member")
        decode(bz2.compress(plain, level), plain)
        if reference:
            restored = subprocess.check_output([reference, "-dc"], input=wire)
            if restored != plain:
                raise AssertionError(f"Reference failed to decode BZh{level}")
            decode(subprocess.check_output([reference, "-c", f"-{level}"], input=plain), plain)
        return wire

    noise = random.Random(32).randbytes(8192)
    runs = b"".join(bytes([n % 256]) * n for n in (3, 4, 5, 254, 255, 256, 65777))
    sample = bytes(range(256)) + noise + runs + b"block sorting\n" * 100
    members = [check(sample, level) for level in range(1, 10)]
    decode(b"".join(members), sample * len(members))
    for plain in (b"", b"A", b"abc" * 70000, b"aaaaBBBB" * 10001):
        check(plain, 1)
    for count in (99999, 100000, 100001):
        check((b"ab" * 50001)[:count], 1)
    print("Cross-decoded levels 1 to 9 with Python bz2", reference)


if __name__ == "__main__":
    with tempfile.TemporaryDirectory() as work:
        run(sys.argv[1], sys.argv[2] if len(sys.argv) > 2 else "", Path(work))
