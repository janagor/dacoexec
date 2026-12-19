"""Regenerate the offline fixtures using the standalone test tool."""
from pathlib import Path
from struct import pack
from subprocess import run
from tempfile import TemporaryDirectory
from zlib import crc32

here = Path(__file__).resolve().parent


def archive(data=b"", body=None):
    frame = b""
    if data:
        raw = body is None
        if raw:
            body = data
        frame = pack("<BIII", int(not raw), len(data), len(body), crc32(data)) + body
    return b"DFE1" + bytes(4) + frame + b"\xff" + bytes(12)


def sample(log):
    # Long enough to keep the requested log. At least one rare symbol.
    size = (4 << log) + 1 + (log % 2)
    prefix = bytes(range(256)) if log >= 9 else bytes([7])
    return prefix + (b"\x00\x00\x00\x01" * size)[:size - len(prefix)]


def compress(data, mode, expected=0):
    with TemporaryDirectory() as work:
        source = Path(work) / "plain"
        dest = Path(work) / "body"
        source.write_bytes(data)
        result = run(["out/fse-tool", str(mode), source, dest])
        assert result.returncode == expected, mode
        if expected == 0:
            return dest.read_bytes()


if __name__ == "__main__":
    for precision in range(5, 13):
        compressed = compress(sample(precision), precision)
        assert (compressed[0] & 15) + 5 == precision
        (here / f"log{precision}.body").write_bytes(compressed)
    compress(bytes(range(256)), 10, expected=2)
    compress(b"A" * 256, 10, expected=3)
    binary = bytes([0, 1]) * 32
    (here / "binary.dfe").write_bytes(archive(binary, compress(binary, "balanced")))
    (here / "empty.dfe").write_bytes(archive())
    (here / "raw.dfe").write_bytes(archive(b"Z"))
