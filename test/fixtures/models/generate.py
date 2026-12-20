"""Generate DCR1 and DPC1 examples using independent integer interval arithmetic."""
from collections import Counter, defaultdict
from pathlib import Path
from struct import pack
from zlib import crc32

here = Path(__file__).resolve().parent
corpus = here.parents[2] / "fuzz_test/corpus"


def intervals(data, order, method):
    # Small samples never rescale or reach the triple cap.
    rows = defaultdict(Counter)
    for pos, byte in enumerate(data):
        keys = [data[pos - k:pos] for k in range(min(order, pos), -1, -1)]
        if order < 3:
            row = rows[keys[0]]
            yield byte + sum(n for b, n in row.items() if b < byte), 1 + row[byte], 256 + sum(row.values())
            row[byte] += 1
            continue
        eligible = set(range(256))
        for key in keys:
            row = rows[key]
            present = sorted(eligible.intersection(row))
            if not present:
                continue
            weights = [row[b] if method == 1 else 2 * row[b] - 1 for b in present] + [len(present)]
            i = present.index(byte) if byte in present else len(present)
            yield sum(weights[:i]), weights[i], sum(weights)
            if byte in present:
                break
            eligible.difference_update(present)
        else:
            yield sorted(eligible).index(byte), 1, len(eligible)
        for key in keys:
            rows[key][byte] += 1


def encode(trace):
    # Arbitrary-precision lower endpoint, no carry cache.
    low, width, length = 0, 0xffffffff, 5
    for start, count, total in trace:
        unit = width // total
        low += unit * start
        width = unit * count
        while width < 1 << 24:
            width <<= 8
            low <<= 8
            length += 1
    return low.to_bytes(length, 'big')


def frame(tag, data, body):
    return pack("<BIII", tag, len(data), len(body), crc32(data)) + body


sample = b"ABXCBYABZABYABXABZ" * 8
(corpus / "models_round_trip/sample").write_bytes(sample)
for magic, name, profiles in [(b"DCR1", "context_range", ["range1", "range2"]),
                              (b"DPC1", "ppm3", ["ppm-c", "ppm-d"])]:
    folder = corpus / (name + "_decoder")
    header, end = magic + bytes(4), b"\xff" + bytes(12)
    (here / (name + "-empty.bin")).write_bytes(header + end)
    (here / (name + "-raw.bin")).write_bytes(header + frame(0, b"Z", b"Z") + end)
    mixed = header
    for tag, profile in enumerate(profiles, 1):
        order = tag if magic == b"DCR1" else 3
        body = encode(intervals(sample, order, tag))
        assert len(body) < len(sample)
        compressed = frame(tag, sample, body)
        wire = header + compressed + end
        (here / (profile + ".bin")).write_bytes(wire)
        (folder / profile).write_bytes(wire)
        mixed += compressed
        (folder / (profile + "-short")).write_bytes(header + frame(tag, sample, body[:4]) + end)
        (folder / (profile + "-trailing")).write_bytes(header + frame(tag, sample, body + b"\0") + end)
        run = b"A" * 32
        print(profile, (header + frame(tag, run, encode(intervals(run, order, tag))) + b"\0").hex())
        print("tie", next(n for n in range(1, 100) if len(encode(intervals(run[:n], order, tag))) == n))
    (folder / "mixed").write_bytes(mixed + end)
    (folder / "unknown").write_bytes(header + frame(3, sample, body) + end)
