"""Compare complete mixed codewords with independent arbitrary-precision encoders."""

from pathlib import Path
import random
import subprocess
import sys


def leb(x, signed=False):
    low, high = (-64, 63) if signed else (0, 127)
    if low <= x <= high:
        return f"{x % 128:08b}"
    return f"{128 + x % 128:08b}" + leb(x // 128, signed)


def fibonacci(x):
    a, b = 1, 2
    while b <= x:
        a, b = b, a + b
    digits = "1"
    while a:
        digits = ("1" if x >= a else "0") + digits
        if x >= a:
            x -= a
        if a == 1:
            break
        a, b = b - a, a
    return digits


def omega(x):
    return "" if x == 1 else omega(x.bit_length() - 1) + f"{x:b}"


def record(x, signed, k):
    positive = max(1, x)
    zigzag = 2 * signed if signed >= 0 else -2 * signed - 1
    quotient, remainder = divmod(x, 2**k)
    prefix = f"{quotient + 1:b}"
    bits = (
        leb(x) + leb(signed, True) + leb(zigzag)
        + fibonacci(positive) + omega(positive) + "0"
        + "0" * (len(prefix) - 1) + prefix
        + (f"{remainder:0{k}b}" if k else "")
    )
    padded = bits + "0" * (-len(bits) % 8)
    return f"{len(bits)} {int(padded, 2):0{len(padded) // 4}x}"


maximum = 2**64 - 1
fixtures = [(0, 0, 0), (624485, -624485, 3), (maximum, -(2**63), 0),
            (maximum, 2**63 - 1, 63)]


def cases():
    yield from fixtures
    for x in range(65536):
        yield x, x - 32768, x % 64
    for power in range(64):
        for x in (2**power - 1, 2**power, 2**power + 1, maximum):
            for k in (0, power, 63):
                yield x, x - 2**63, k
    rng = random.Random(20)
    for _ in range(4096):
        yield rng.getrandbits(64), rng.getrandbits(64) - 2**63, rng.randrange(64)


if __name__ == "__main__":
    if sys.argv[1] == "--fixtures":
        directory = Path(__file__).resolve().parents[1] / "fixtures" / "integer"
        for index, case in enumerate(fixtures):
            (directory / f"{index}.bin").write_bytes(bytes.fromhex(record(*case).split()[1]))
            print(case, record(*case))
    else:
        inputs = "".join(f"{x} {s} {k}\n" for x, s, k in cases())
        result = subprocess.run([sys.argv[1]], input=inputs, text=True, stdout=subprocess.PIPE, check=True)
        lines = result.stdout.splitlines()
        if len(lines) != inputs.count("\n"):
            raise ValueError(f"Unexpected record count {len(lines)}")
        for case, actual in zip(cases(), lines):
            expected = record(*case)
            if actual != expected:
                raise ValueError(f"{case}: got {actual}, expected {expected}")
        print(f"{len(lines)} mixed integer records verified")
