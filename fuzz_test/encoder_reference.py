"""Decode the native round-trip harness outputs independently in Python."""

import gzip
from pathlib import Path
import subprocess
import sys
import zlib

LIMIT = 4096
WINDOWS = {"deflate": -15, "zlib": 15, "gzip": 31}
HEADERS = {
    "deflate": b"",
    "zlib": bytes.fromhex("78 9c"),
    "gzip": bytes.fromhex("1f 8b 08 00 00 00 00 00 00 ff"),
}


def verify(codec, mode, plain, wire):
    parts = [plain]
    if codec == "gzip" and mode == "split":
        cut = len(plain) // 2
        parts = [plain[:cut], plain[cut:]]
    remaining = wire
    for part in parts:
        if not remaining.startswith(HEADERS[codec]):
            raise AssertionError("incorrect wrapper header")
        # zlib verifies the wrapper trailer and checksums before setting eof.
        # Bound expansion even if a defect changes a length or distance.
        stream = zlib.decompressobj(WINDOWS[codec])
        if stream.decompress(remaining, len(part) + 1) != part:
            raise AssertionError("plaintext mismatch")
        if not stream.eof or stream.unconsumed_tail:
            raise AssertionError("incomplete or oversized member")
        remaining = stream.unused_data
    if remaining:
        raise AssertionError("extra member or trailing data")
    if codec == "gzip" and gzip.decompress(wire) != plain:
        raise AssertionError("concatenated gzip plaintext mismatch")


def replay(executable, codec, plain):
    for mode in ("full", "split"):
        result = subprocess.run(
            [executable, codec, mode], input=plain, stdout=subprocess.PIPE, timeout=5, check=True
        )
        verify(codec, mode, plain, result.stdout)


def run(executable, codec, *folders):
    # At 514 bytes, each of the two gzip members ends on a block boundary.
    boundaries = (0, 1, 256, 257, 258, 514, LIMIT)
    for size in boundaries:
        replay(executable, codec, bytes(size))
    total = 0
    for folder in folders:
        for path in sorted(Path(folder).iterdir()):
            if not path.is_file():
                continue
            with path.open("rb") as source:
                plain = source.read(LIMIT + 1)
            if len(plain) > LIMIT:
                raise AssertionError(f"oversized corpus input {path}")
            try:
                replay(executable, codec, plain)
            except (AssertionError, zlib.error, OSError, subprocess.SubprocessError) as error:
                raise AssertionError(f"{path}: {error}") from error
            total += 1
    if not total:
        raise AssertionError(f"missing {codec} encoder corpus inputs")
    print(
        f"{codec}: both block sizes passed for {total} corpus inputs and {len(boundaries)} boundaries"
    )


if __name__ == "__main__":
    run(*sys.argv[1:])
