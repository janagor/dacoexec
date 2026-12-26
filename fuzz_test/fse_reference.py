"""Cross-check DFE1 corpora with a bounded integer model of the standalone format."""

from pathlib import Path
import runpy
import struct
import subprocess
import sys
import zlib


LIMIT = 65536
HEADER = struct.Struct("<BIII")
MAGIC = b"DFE1" + bytes(4)


def decode_body(body, size):
    # A single arbitrary-precision integer supports reads from either end.
    bits = int.from_bytes(body, "little")
    front = 0
    back = bits.bit_length() - 1
    if size < 3 or not body or not body[-1]:
        raise ValueError

    def take(width):
        nonlocal front
        front += width
        if front > back:
            raise ValueError
        return (bits >> (front - width)) % (1 << width)

    def pop(width):
        nonlocal back
        back -= width
        if back < front:
            raise ValueError
        return (bits >> back) % (1 << width)

    log = take(4) + 5
    if log > 12:
        raise ValueError
    remaining = length = 1 << log
    counts = []
    while remaining > 0:
        width = (remaining + 1).bit_length() - 1
        cutoff = (2 << width) - remaining - 2
        value = take(width)
        if value >= cutoff and take(1):
            value += (1 << width) - cutoff
        counts.append(value - 1)
        remaining -= abs(value - 1)
        if value == 1:
            while True:
                zeros = take(2)
                counts.extend([0] * zeros)
                if len(counts) >= 256:
                    raise ValueError
                if zeros < 3:
                    break
        if len(counts) > 256:
            raise ValueError
    if remaining or sum(bool(count) for count in counts) < 2:
        raise ValueError
    front = (front + 7) // 8 * 8

    # Low-probability rows occupy the final slots in reverse byte order.
    reserved = [i for i, count in enumerate(counts) if count < 0][::-1]
    normal = length - len(reserved)
    spread = [None] * normal + reserved
    stride = length // 2 + length // 8 + 3
    slots = (i * stride % length for i in range(length) if i * stride % length < normal)
    for symbol, count in enumerate(counts):
        for _ in range(count):
            spread[next(slots)] = symbol

    seen = [0] * 256
    rows = []
    for symbol in spread:
        rank = abs(counts[symbol]) + seen[symbol]
        width = log + 1 - rank.bit_length()
        rows.append((symbol, width, (rank << width) - length, seen[symbol] == 0))
        seen[symbol] += 1

    states = [pop(log), pop(log)]
    plain = bytearray()
    for index in range(size):
        lane = index % 2
        symbol, width, base, initial = rows[states[lane]]
        plain.append(symbol)
        if index + 2 < size:
            states[lane] = base + pop(width)
        elif not initial:
            raise ValueError
    if front != back:
        raise ValueError
    return plain


def reference(wire):
    verified = bytearray()
    start = len(MAGIC)
    if not wire.startswith(MAGIC):
        return 2, verified
    while start + HEADER.size <= len(wire):
        tag, size, stored, crc = HEADER.unpack_from(wire, start)
        start += HEADER.size
        if tag == 255 and not (size or stored or crc) and start == len(wire):
            return 0, verified
        if tag not in (0, 1) or not 1 <= size <= LIMIT - len(verified):
            break
        if not 1 <= stored <= LIMIT or start + stored > len(wire):
            break
        body = wire[start:start + stored]
        start += stored
        try:
            frame = decode_body(body, size) if tag else body
        except ValueError:
            break
        if len(frame) != size or zlib.crc32(frame) != crc:
            break
        verified.extend(frame)
    return 2, verified


def check(driver, harness, data, name):
    if harness == "fse_decoder":
        actual = subprocess.run([driver, harness], input=data, capture_output=True)
        if reference(data) != (actual.returncode, actual.stdout):
            raise AssertionError(f"DFE1 acceptance or verified prefix differs for {name}")
    else:
        plain = data[:4096]
        encoded = subprocess.run([driver, "fse", harness], input=plain, capture_output=True, check=True)
        if reference(encoded.stdout) != (0, plain):
            raise AssertionError(f"DFE1 round trip differs for {name}")


def main():
    driver, harness, *directories = sys.argv[1:]
    # Qualify the independent reader on the committed upstream blocks.
    fixtures = Path(__file__).resolve().parents[1] / "test" / "fixtures" / "fse"
    recipes = runpy.run_path(str(fixtures / "generate.py"))
    for log in range(5, 13):
        plain = recipes["sample"](log)
        body = (fixtures / f"log{log}.body").read_bytes()
        wire = recipes["archive"](plain, body)
        if reference(wire) != (0, plain):
            raise AssertionError(f"Bad reference decode at log {log}")
        if harness == "fse_decoder":
            check(driver, harness, wire, f"log{log}")

    count = 0
    for directory in directories:
        for path in sorted(Path(directory).glob("*")):
            if path.is_file():
                check(driver, harness, path.read_bytes(), path)
                count += 1
    if not count:
        raise AssertionError("Missing corpus")
    print(f"Checked {count} {harness} inputs and all eight FSE logs")


if __name__ == "__main__":
    main()
