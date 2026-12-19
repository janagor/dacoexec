"""Decode raw Python zlib streams with the CLI and check atomic failures."""

import random
import subprocess
import sys
import tempfile
import zlib
from pathlib import Path


def check_stream(cli, directory, encoded, expected):
    source, target = directory / "in.raw", directory / "out.bin"
    source.write_bytes(encoded)
    subprocess.run([cli, "decompress", "--format", "deflate", "--force",
                    "--max-output-size", str(len(expected)), source, target], check=True)
    if target.read_bytes() != expected:
        raise AssertionError(f"decoded bytes differ for {len(encoded)}-byte stream")


def check_failure(cli, directory, encoded, *options):
    source, target = directory / "in.raw", directory / "out.bin"
    source.write_bytes(encoded)
    target.write_bytes(b"preserve me")
    result = subprocess.run([cli, "decompress", "--force", *options, source, target],
                            capture_output=True)
    if result.returncode == 0 or target.read_bytes() != b"preserve me":
        raise AssertionError(f"failed decode replaced destination with options {options}")


def run(cli, directory):
    # Hand-packed final blocks. Check BFINAL and BTYPE independently of
    # zlib's strategy heuristics, which can still select stored blocks.
    for block_type, vector, plain in [
        (0, "010000ffff", b""),
        (1, "0300", b""),
        (1, "73040200", b"AAAA"),
        (2, "05c0b50900000000a0dbfcff2911", b"A"),
    ]:
        raw = bytes.fromhex(vector)
        if raw[0] & 7 != (block_type << 1) | 1 or zlib.decompress(raw, -15) != plain:
            raise AssertionError(f"invalid independent vector {vector}")
        check_stream(cli, directory, raw, plain)

    rng = random.Random(1951)
    random_bytes = bytes(rng.randrange(256) for _ in range(70000))
    text = b"raw RFC 1951 streams have no checksum\n" * 2048
    inputs = [b"", b"\xff", bytes(range(256)), b"a" * 65537, b"ab" * 32768,
              random_bytes, text]
    seen = set()
    for level in (0, 1, 6, 9):
        for strategy in (zlib.Z_DEFAULT_STRATEGY, zlib.Z_FIXED):
            for plain in inputs:
                encoder = zlib.compressobj(level, wbits=-15, strategy=strategy)
                raw = encoder.compress(plain) + encoder.flush()
                seen.add((raw[0] >> 1) & 3)
                check_stream(cli, directory, raw, plain)

    if seen != {0, 1, 2}:
        raise AssertionError(f"unexpected zlib first block types {seen}")

    # Z_SYNC_FLUSH introduces a stored block and preserves match history.
    prefix = random_bytes[:16384]
    encoder = zlib.compressobj(6, wbits=-15)
    raw = encoder.compress(prefix) + encoder.flush(zlib.Z_SYNC_FLUSH)
    raw += encoder.compress(prefix) + encoder.flush()
    check_stream(cli, directory, raw, prefix * 2)
    check_failure(cli, directory, raw)
    explicit = ("--format", "deflate")
    check_failure(cli, directory, raw[:-1], *explicit)
    check_failure(cli, directory, raw + b"\0", *explicit)
    check_failure(cli, directory, raw + raw, *explicit)
    check_failure(cli, directory, raw, *explicit, "--max-output-size", "32767")
    print(f"zlib {zlib.ZLIB_RUNTIME_VERSION}, stored, fixed and dynamic streams passed")


if __name__ == "__main__":
    with tempfile.TemporaryDirectory() as work:
        run(sys.argv[1], Path(work))
