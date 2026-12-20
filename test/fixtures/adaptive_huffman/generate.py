"""Generate DAH1 archives and update traces without using dacoexec."""
import struct
import zlib
from pathlib import Path


class Node:
    def __init__(self, number=512, parent=None, symbol=None):
        self.number = number
        self.parent = parent
        self.symbol = symbol
        self.weight = int(symbol is not None)
        self.children = []

    def path(self):
        if self.parent is None:
            return ""
        return self.parent.path() + str(self.parent.children.index(self))

    def exchange(self, other):
        a, b = self.parent, other.parent
        i, j = a.children.index(self), b.children.index(other)
        a.children[i], b.children[j] = other, self
        self.parent, other.parent = b, a
        self.number, other.number = other.number, self.number


def encode(data, trace=None):
    nyt = Node()
    nodes = [nyt]
    bits = ""
    for byte in data:
        node = next((n for n in nodes if n.symbol == byte), nyt)
        bits += node.path()
        if node is nyt:
            bits += f"{byte:08b}"
            nyt = Node(node.number - 2, node)
            node.children = [nyt, Node(node.number - 1, node, byte)]
            nodes.extend(node.children)
            node.weight = 1
            node = node.parent
        while node:
            leader = max((n for n in nodes if n.weight == node.weight),
                         key=lambda n: n.number)
            if leader not in (node, node.parent):
                node.exchange(leader)
            node.weight += 1
            node = node.parent
        if trace is not None:
            print(byte, len(nodes), file=trace)
            for n in nodes:
                print(n.number, n.path() or "-", n.weight,
                      n.symbol if n.symbol is not None else -1, file=trace)
    bits += "0" * (-len(bits) % 8)
    return bytes(int(bits[i:i+8], 2) for i in range(0, len(bits), 8))


def frame(data, override=None):
    body = encode(data) if override is None else override
    coded = len(body) < len(data)
    if not coded:
        body = data
    return struct.pack("<BIII", coded, len(data), len(body), zlib.crc32(data)) + body


directory = Path(__file__).parent
sample = b"ABRACADABRA!BADCABBCDBBBACDAAA" * 2
with (directory / "trace.txt").open("w", encoding="ascii", newline="\n") as out:
    encode(sample, out)

repeat = b"A" * 6
frames = {
    "empty": b"",
    "raw": frame(b"Z"),
    "repeat": frame(repeat),
    "tie": frame(b"AA"),
    "mixed": frame(sample),
    "padding": frame(repeat, bytes.fromhex("41 f9")),
    "duplicate": frame(repeat) + frame(repeat, bytes.fromhex("41 20 80")),
}
for name, data in frames.items():
    archive = b"DAH1" + bytes(4) + data + b"\xff" + bytes(12)
    (directory / (name + ".dah")).write_bytes(archive)
    seeds = directory.parents[2] / "fuzz_test/corpus/adaptive_huffman_decoder"
    (seeds / name).write_bytes(archive)
