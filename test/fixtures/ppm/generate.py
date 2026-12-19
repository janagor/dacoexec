"""Reproduce the DPP1 fixtures and decoder corpus with Python 3."""
from collections import Counter, defaultdict
from pathlib import Path
from struct import pack
from zlib import crc32

here = Path(__file__).resolve().parent
corpus = here.parents[2] / "fuzz_test/corpus/ppm_decoder"


def intervals(data):
    rows = defaultdict(Counter)
    for pos, byte in enumerate(data):
        keys = [data[pos - k:pos] for k in range(min(2, pos), -1, -1)]
        eligible = set(range(256))
        for key in keys:
            row = rows[key]
            present = sorted(eligible.intersection(row))
            if not present:
                continue
            weights = [row[b] for b in present] + [len(present)]
            i = present.index(byte) if byte in present else len(present)
            yield sum(weights[:i]), weights[i], sum(weights)
            if byte in present:
                break
            eligible.difference_update(present)
        else:
            yield sorted(eligible).index(byte), 1, len(eligible)
        for key in keys:
            row = rows[key]
            row[byte] += 1
            if sum(row.values()) > 32768:
                rows[key] = Counter({b: (n + 1) // 2 for b, n in row.items()})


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


def archive(data=b"", body=None):
    frame = b""
    if data:
        raw = body is None
        if raw:
            body = data
        frame = pack("<BIII", int(not raw), len(data), len(body), crc32(data)) + body
    return b"DPP1" + bytes(4) + frame + b"\xff" + bytes(12)


sample = b"ABXCBYABZABYABXABZ" * 3
trace = list(intervals(sample))
(here / "escape.trace").write_text("".join(f"{c} {f} {t}\n" for c, f, t in trace))
repeat = b"A" * 16
body = encode(intervals(repeat))
tie = b"A" * 6
assert len(encode(intervals(tie))) == len(tie)
cases = {
    "empty": archive(),
    "raw": archive(b"Z"),
    "expanded": archive(b"A", encode(intervals(b"A"))),
    "tie": archive(tie),
    "repeat": archive(repeat, body),
    "escape": archive(sample, encode(trace)),
}
for name, wire in cases.items():
    (here / (name + ".dpp")).write_bytes(wire)
    (corpus / name).write_bytes(wire)

# The 257th byte has a fresh suffix. ESC at order zero excludes all 256 bytes.
alphabet = bytes(range(256))
invalid = encode(list(intervals(alphabet)) + [(256, 256, 512)])
(corpus / "impossible").write_bytes(archive(alphabet + b"A", invalid))
(corpus / "short").write_bytes(archive(repeat, body[:4]))
(corpus / "trailing").write_bytes(archive(repeat, body + b"\0"))
(corpus / "bad-endpoint").write_bytes(archive(repeat, body[:-1] + bytes([body[-1] ^ 1])))
