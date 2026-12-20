"""Independent scalar oracle using bit strings and arbitrary-precision integers."""
from random import Random


def change(value):
    if not value:
        return "0"
    for prefix, width in [("10", 7), ("110", 9), ("1110", 12), ("1111", 64)]:
        if -(2 ** (width - 1)) <= value < 2 ** (width - 1):
            return prefix + format(value % (2**width), f"0{width}b")
    raise ValueError(value)


def encode(samples):
    previous = interval = value = 0
    start = end = 0
    fields = []
    for i, (tick, bits) in enumerate(samples):
        delta = tick - previous
        assert 0 <= delta < 2**64
        fields.append(f"{delta:064b}" if i < 2 else change(delta - interval))
        previous, interval = tick, delta

        xor = f"{bits ^ value:064b}"
        if i == 0:
            fields.append(xor)
        elif bits == value:
            fields.append("0")
        else:
            left, right = xor.index("1"), xor.rindex("1") + 1
            if left >= start and right <= end:
                fields.append("10")
            else:
                start, end = left, right
                fields.append(f"11{start:06b}{end-start-1:06b}")
            fields.append(xor[start:end])
        value = bits
    stream = "".join(fields)
    stream += "0" * (-len(stream) % 8)
    return bytes(int(stream[i:i+8], 2) for i in range(0, len(stream), 8))


def cases():
    yield [(2**64 - 1, 0x7ff0000000000001)]
    yield [(0, 0), (2**64 - 1, 2**64 - 1)]
    for delta in [-2**63, -2049, -2048, -257, -256, -65, -64, -1,
                  0, 1, 63, 64, 255, 256, 2047, 2048, 2**63 - 1]:
        yield [(0, 0), (max(0, -delta), 1), (abs(delta), 0)]
    special = [0, 2**63, 0x7ff0000000000000, 0xfff0000000000000,
               0x7ff8000000000001, 0x7ff8000000000002, 0x7ff0000000000001]
    yield list(zip([7, 7, 9, 10, 11, 12, 12], special))
    yield [(3*i, v) for i, v in enumerate([0, 0x90, 0x90, 0x80, 0, 2**64-1, 0])]
    for width in range(1, 65):
        yield [(0, 0), (0, 2**width-1), (1, 2**width-2)]
    rng = Random(30)
    yield [(i*i, rng.getrandbits(64)) for i in range(256)]
    yield [(i, i) for i in range(256)]
    yield [(i, ord(c)) for i, c in enumerate("time series " * 8)]


if __name__ == "__main__":
    for samples in cases():
        print(len(samples), *(x for point in samples for x in point), encode(samples).hex())
