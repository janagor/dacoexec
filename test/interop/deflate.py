"""Cross-decode raw DEFLATE streams with Python zlib and check atomic failures."""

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


def check_encoder(cli, directory, plain, block_size=None):
    source, target = directory / "plain.bin", directory / "encoded.raw"
    source.write_bytes(plain)
    options = [] if block_size is None else ["--block-size", str(block_size)]
    subprocess.run([cli, "compress", "--algorithm", "deflate", "--force",
                    *options, source, target], check=True)
    raw = target.read_bytes()
    decoder = zlib.decompressobj(-15)
    actual = decoder.decompress(raw) + decoder.flush()
    if not decoder.eof or decoder.unused_data or decoder.unconsumed_tail:
        raise AssertionError(f"raw stream did not end exactly after {len(raw)} bytes")
    if actual != plain:
        raise AssertionError(f"zlib decoded different bytes for input length {len(plain)}")
    check_stream(cli, directory, raw, plain)
    return raw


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
        (2, "0dc1b50900000000a0ffbf7600", b""),  # Repeat 17 crosses into distances.
        (2, "15ddb50900000000a0ffbff615", b""),  # Repeat 18 crosses into distances.
        (2, "edc0b50900000000a0ffbff61201", b""),  # All 286 literal/length widths.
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
    for size in (0, 1, 32768, 65534, 65535, 65536, 70000):
        for plain in (random_bytes[:size], text[:size]):
            raw = check_encoder(cli, directory, plain)
            if size == 65536 and raw != check_encoder(cli, directory, plain, 65535):
                raise AssertionError("CLI default block size differs from 65535")
    check_encoder(cli, directory, b"single-byte blocks", 1)
    check_encoder(cli, directory, bytes(range(256)) * 4, 257)

    # The second block repeats a full stored window. It can only be this
    # compact if matching includes the preceding block at distance 32768.
    window = random_bytes[:32768]
    linked = check_encoder(cli, directory, window * 2, len(window))
    if linked[0] != 0 or linked[5:32773] != window or len(linked) > 34000:
        raise AssertionError("missing cross-block match after stored data")

    # Distinct triples with a fixed delimiter skew the literal alphabet
    # without producing any match. Repetition uses a single distance code.
    literals = b"".join(bytes((i, j, 255)) for i in range(32) for j in range(32))
    for block_type, plain in [(0, random_bytes[:4096]), (1, b"A" * 64),
                              (2, literals), (2, b"A" * 4096)]:
        raw = check_encoder(cli, directory, plain)
        if raw[0] & 7 != (block_type << 1) | 1:
            raise AssertionError(f"expected project block type {block_type} for {len(plain)} bytes")
    check_encoder(cli, directory, random_bytes[:4096] + b"A" * 4096 + b"!", 4096)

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
    # zlib accepts symbol 284 with extra 31. The strict profile requires
    # canonical symbol 285 for a 258-byte match.
    noncanonical = bytes.fromhex("731cf90000")
    if zlib.decompress(noncanonical, -15) != b"A" * 259:
        raise AssertionError("invalid alternate-length fixture")
    check_failure(cli, directory, noncanonical, *explicit)
    print(f"zlib {zlib.ZLIB_RUNTIME_VERSION}, stored, fixed and dynamic streams passed")


if __name__ == "__main__":
    with tempfile.TemporaryDirectory() as work:
        run(sys.argv[1], Path(work))
