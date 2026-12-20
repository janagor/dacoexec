"""Generate two independent DAN1 vectors and an invalid-state corpus seed."""
from pathlib import Path
from struct import pack
from zlib import crc32


def archive(data):
    # Both samples have a uniform distribution over their observed symbols.
    symbols = sorted(set(data))
    frequency = 4096 // len(symbols)
    model = pack("<BH", 12, len(symbols))
    for symbol in symbols:
        model += pack("<BH", symbol, frequency - 1)
    states = [2**23] * 4
    stack = bytearray()
    for i in reversed(range(len(data))):
        x = states[i % 4]
        start = symbols.index(data[i]) * frequency
        while True:
            q, r = divmod(x, frequency)
            trial = 4096 * q + start + r
            if trial < 2**31:
                break
            x, low = divmod(x, 256)
            stack.append(low)
        states[i % 4] = trial
    body = pack("<4I", *states) + stack[::-1]
    frame = pack("<BIII", 3, len(data), len(body), crc32(data))
    return b"DAN1" + bytes(4) + frame + model + body + b"\xff" + bytes(12)


root = Path(__file__).resolve().parent
(root / "repeated.dan").write_bytes(archive(b"A" * 4096))
corpus = root.parents[2] / "fuzz_test/corpus/ans_decoder"
wire = bytearray(archive(b"ABBAABAB" * 16))
(corpus / "rans4.dan").write_bytes(wire)
wire[42:46] = bytes(4)  # Lane 3 below L.
(corpus / "rans4-invalid.dan").write_bytes(wire)
