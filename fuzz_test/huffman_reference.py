"""Independently verify DHF1 acceptance and publication for each decoder seed."""

from collections import Counter
from pathlib import Path
import struct
import subprocess
import sys
import zlib


FRAME_LIMIT = 65536
HEADER = struct.Struct("<BIII")


def expand(widths, payload, expected):
    if max(widths) > 32:
        return None
    symbols = sorted((w, s) for s, w in enumerate(widths) if w)
    if len(symbols) == 1:
        if symbols[0][0] != 1:
            return None
    elif sum(1 << (32 - width) for width, _ in symbols) != 1 << 32:
        return None
    codes = {}
    code = previous = 0
    for width, symbol in symbols:
        code <<= width - previous
        codes[width, code] = symbol
        previous = width
        code += 1
    plain = bytearray()
    code = width = 0
    for index, value in enumerate(payload):
        for shift in range(7, -1, -1):
            code = (code << 1) | ((value >> shift) & 1)
            width += 1
            if (width, code) in codes:
                plain.append(codes[width, code])
                if len(plain) == expected:
                    if index + 1 != len(payload) or value & ((1 << shift) - 1):
                        return None
                    return plain
                code = width = 0
            elif width >= 32:
                return None
    return None


def reference(wire, cap):
    verified = bytearray()
    if wire[:8] != b"DHF1" + bytes(4):
        return 2, verified
    start = 8
    while start + HEADER.size <= len(wire):
        tag, plain_size, stored, crc = HEADER.unpack_from(wire, start)
        start += HEADER.size
        if tag == 255 and not (plain_size or stored or crc) and start == len(wire):
            return 0, verified
        if tag not in (0, 1) or not 1 <= plain_size <= FRAME_LIMIT:
            break
        if not 1 <= stored <= FRAME_LIMIT or plain_size > cap - len(verified):
            break
        offset = start + (256 if tag else 0)
        end = offset + stored
        if end > len(wire):
            break
        plain = wire[offset:end]
        if tag:
            plain = expand(wire[start:offset], plain, plain_size)
        if plain is None or len(plain) != plain_size or zlib.crc32(plain) != crc:
            break
        verified.extend(plain)
        start = end
    return 2, verified


def main():
    driver, harness, *directories = sys.argv[1:]
    cap = FRAME_LIMIT * (4 if harness == "frame_parser" else 1)
    counts = Counter()
    for directory in directories:
        for path in sorted(Path(directory).glob("*")):
            if not path.is_file():
                continue
            if path.stat().st_size > FRAME_LIMIT:
                raise AssertionError(f"oversized fixture {path}")
            wire = path.read_bytes()
            status, expected = reference(wire, cap)
            actual = subprocess.run(
                [driver, harness], input=wire, capture_output=True, timeout=5
            )
            if actual.returncode != status or actual.stdout != expected:
                raise AssertionError(
                    f"DHF1 outcome or published prefix differs for {path}"
                )
            counts[status] += 1
    if not counts[0] or not counts[2]:
        raise AssertionError("both valid and invalid archives are required")
    print(f"{harness} matched {counts[0]} accepted and {counts[2]} rejected archives")


if __name__ == "__main__":
    main()
