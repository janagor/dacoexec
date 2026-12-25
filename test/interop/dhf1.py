"""Generate DHF1 archives independently and compare both CLI directions."""

from collections import Counter
import heapq
from pathlib import Path
import random
import struct
import subprocess
import sys
import tempfile
import zlib


SIGNATURE = b"DHF1" + bytes(4)
END = b"\xff" + bytes(12)


def widths_for(plain):
    heap = [(n, [symbol]) for symbol, n in Counter(plain).items()]
    heapq.heapify(heap)
    widths = bytearray(256)
    if len(heap) == 1:
        widths[heap[0][1][0]] = 1
    while len(heap) > 1:
        a, left = heapq.heappop(heap)
        b, right = heapq.heappop(heap)
        merged = sorted(left + right)
        for symbol in merged:
            widths[symbol] += 1
        heapq.heappush(heap, (a + b, merged))
    return widths


def frame(plain, widths=None):
    automatic = widths is None
    if automatic:
        widths = widths_for(plain)
        length = sum(widths[symbol] for symbol in plain)
        if max(widths) > 32 or 256 + (length + 7) // 8 >= len(plain):
            return (
                struct.pack("<BIII", 0, len(plain), len(plain), zlib.crc32(plain))
                + plain
            )
    code = previous = 0
    table = {}
    for width, symbol in sorted((w, s) for s, w in enumerate(widths) if w):
        code <<= width - previous
        table[symbol] = f"{code:0{width}b}"
        code += 1
        previous = width
    bits = "".join(table[symbol] for symbol in plain)
    bits += "0" * (-len(bits) % 8)
    payload = int(bits, 2).to_bytes(len(bits) // 8, "big")
    header = struct.pack("<BIII", 1, len(plain), len(payload), zlib.crc32(plain))
    return header + widths + payload


def archive_for(plain, size):
    return (
        SIGNATURE
        + b"".join(frame(plain[i : i + size]) for i in range(0, len(plain), size))
        + END
    )


def replay(driver, harness, directories):
    cross = harness == "cross_codec_round_trip"
    limit = 4096 if cross else 65536
    count = 0
    for directory in directories:
        for path in sorted(Path(directory).glob("*")):
            if not path.is_file():
                continue
            if path.stat().st_size > limit:
                raise AssertionError(f"oversized DHF1 fixture {path}")
            plain = path.read_bytes()
            size = 1024 << (plain[0] % 4) if plain and cross else 1024
            result = subprocess.run(
                [driver, "huffman", harness],
                check=True,
                input=plain,
                capture_output=True,
                timeout=5,
            )
            if result.stdout != archive_for(plain, size):
                raise AssertionError(f"unexpected DHF1 output for {path}")
            count += 1
    if not count:
        raise AssertionError("missing DHF1 encoder corpus")
    print(f"{harness} matched {count} independent DHF1 encodings")


def main():
    cli = Path(sys.argv[1]).resolve()
    if len(sys.argv) > 2:
        replay(cli, sys.argv[2], sys.argv[3:])
        return
    with tempfile.TemporaryDirectory() as directory:
        work = Path(directory)
        wire = work / "wire.dhf"
        text = work / "plain.bin"

        def verify(archive, expected):
            wire.write_bytes(archive)
            subprocess.run([cli, "decompress", "--force", wire, text], check=True)
            if text.read_bytes() != expected:
                raise AssertionError("independent archive decoded incorrectly")

        rng = random.Random(138)
        fixtures = [
            (1, b""),
            (1, b"x"),
            (293, b"A" * 293),
            (294, b"A" * 294),
            (1024, b"ab" * 512 + bytes(range(256)) * 4 + b"Z" * 591),
            (4096, bytes(range(256)) + b"\0" * 3800),
            (65536, bytes(rng.randrange(29) for _ in range(65536))),
        ]
        for size, plain in fixtures:
            archive = archive_for(plain, size)
            verify(archive, plain)
            subprocess.run(
                [
                    cli,
                    "compress",
                    "--algorithm",
                    "huffman",
                    "--block-size",
                    str(size),
                    "--force",
                    text,
                    wire,
                ],
                check=True,
            )
            if wire.read_bytes() != archive:
                raise AssertionError(f"unexpected DHF1 output for {len(plain)} bytes")

        # Legal but unprofitable tables the automatic encoder would never select.
        for widths, plain in [
            (bytes(range(1, 33)) + bytes([32]) + bytes(223), bytes(range(33))),
            (bytes([8]) * 256, bytes(range(256))),
            (bytes([7]) + bytes([8]) * 254 + bytes([0]), bytes(range(255))),
        ]:
            verify(SIGNATURE + frame(plain, widths) + END, plain)

        damaged = bytearray(SIGNATURE + frame(b"B" * 511) + END)
        damaged[-len(END) - 1] |= 1
        wire.write_bytes(damaged)
        text.write_bytes(b"previous")
        failure = subprocess.run(
            [cli, "decompress", "--force", wire, text], capture_output=True
        )
        if failure.returncode != 1 or text.read_bytes() != b"previous":
            raise AssertionError("DHF1 padding failure published output")


if __name__ == "__main__":
    main()
