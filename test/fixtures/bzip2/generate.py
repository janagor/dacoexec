"""Generate offline BZh fixtures with bzip2 1.0.8 and check against Python."""
import bz2
from hashlib import sha256
from pathlib import Path
import subprocess
import sys


root = Path(__file__).resolve().parent


def write(name, wire, plain):
    assert bz2.decompress(wire) == plain
    path = root / (name + ".bz2")
    path.write_bytes(wire)
    print(sha256(wire).hexdigest(), "", path.relative_to(root.parents[2]))


def member(name, level, plain):
    wire = subprocess.check_output([sys.argv[1], "-c", f"-{level}"], input=plain)
    assert wire == bz2.compress(plain, level)
    write(name, wire, plain)
    return wire


empty = member("empty", 9, b"")
single = member("single", 1, b"A")
member("runs", 9, b"Z" * 255001)
member("multi", 1, b"abc" * 70000)
for level in range(1, 10):
    member(f"level{level}", level, bytes(range(256)) * 4)
write("concat", empty + single + empty + single, b"AA")
